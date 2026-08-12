# Ethernet / Layer-2 frame reception (Phase 1 & 2)

See `docs/HARDWARE.md` first — this document assumes that board/PHY/GPIO
identification as given.

## Bring-up (Phase 1)

`components/ethernet/pocketlan_eth.c` follows the standard ESP-IDF
`esp_eth` pattern for an internal-EMAC + external-PHY board:

1. `esp_eth_mac_new_esp32()` with an `eth_esp32_emac_config_t` carrying the
   RMII/SMI GPIOs and `EMAC_CLK_EXT_IN` clock mode from `docs/HARDWARE.md`.
2. `esp_eth_phy_new_ip101()` with `phy_addr = 1` and
   `reset_gpio_num = GPIO51`.
3. `esp_eth_driver_install()`, then `esp_eth_new_netif_glue()` +
   `esp_netif_attach()` so DHCP/IPv4 works through the normal `esp_netif`
   path — DHCP is not required for LLDP itself, but Phase 1 asks for it.
4. `ETH_EVENT`/`IP_EVENT` handlers log link up/down, speed/duplex, and the
   DHCP-assigned IPv4/gateway, matching the Phase 1 console output shape.
   **They do this indirectly, via `pocketlan_eth_service()` polled from
   the main task loop, not directly inside the event callbacks** — see the
   incident writeup below for why.

## sys_evt stack overflow (2026-08-11 hardware incident)

### Symptom

First real hardware boot (Waveshare ESP32-P4-ETH, chip rev v1.3,
ESP-IDF v5.5.5) got as far as:

```
esp_eth.netif.netif_glue: e8:f6:0a:e0:cb:96
esp_eth.netif.netif_glue: ethernet attached to netif
```

— both of which are ESP-IDF's *own* internal log lines from
`esp_eth_post_attach()` in `esp_eth_netif_glue.c`, printed synchronously
during `esp_netif_attach()`, before this project's Ethernet driver is even
started — then reproducibly crashed:

```
Guru Meditation Error: Core 0 panic'ed (Stack protection fault).
Detected in task "sys_evt"
```

with a backtrace inside newlib's `_vfprintf_r`/`__sbprintf`. Neither of
this project's own `eth_event_handler` log lines ("Ethernet driver
started", "Ethernet Link UP") ever appeared before the crash, and it
happened again identically after every reboot.

### Investigation

`"sys_evt"` is the task created by `esp_event_loop_create_default()` — the
task that actually runs every registered `ETH_EVENT`/`IP_EVENT` handler.
Its stack size comes from `CONFIG_ESP_SYSTEM_EVENT_TASK_STACK_SIZE`,
which this project never overrode, so it used ESP-IDF's default:

```
config ESP_SYSTEM_EVENT_TASK_STACK_SIZE
    int "Event loop task stack size"
    default 2304
```

— `components/esp_system/Kconfig` in the installed ESP-IDF. 2304 bytes is
the same value ESP-IDF has defaulted to since the original Xtensa ESP32;
there is no ESP32-P4-specific (RISC-V) bump.

Reading the actual init path between `esp_netif_attach()` and the first
`ETH_EVENT` (`components/esp_eth/src/esp_eth_netif_glue.c`,
`esp_eth_new_netif_glue()`): the netif-glue layer registers **its own**
handlers for every `ETH_EVENT`/`IP_EVENT` (`eth_action_start`,
`eth_action_connected`, etc.) *before* this project's
`pocketlan_eth_init()` ever calls `esp_event_handler_instance_register()`.
So for every event, ESP-IDF's own handler runs on `sys_evt` first — and
`eth_action_connected()` alone calls `esp_eth_ioctl()` plus
`esp_netif_action_connected()`, which does real work bringing up the lwIP
netif. This project's *own* handler then ran straight after, on the same
already-touched stack, and (in the pre-fix version) did *more* work on
top of that: up to three separate `esp_eth_ioctl()` calls plus three
separate `ESP_LOGI()` calls per event. Every `ESP_LOGI()` call chains
`esp_log_write()` → `vprintf()` → `_vfprintf_r()` → `__sbprintf()` —
exactly where the panic's backtrace pointed.

Format strings and argument types were checked against the actual
installed headers and ruled out as a cause: `IPSTR`/`IP2STR`
(`esp_netif_ip_addr.h`) expand to `"%d.%d.%d.%d"` with four `uint16_t`
arguments, which is correct (integer-promotes to `int`, matching `%d`
exactly). The `%02x` MAC-byte formatting matches ESP-IDF's own official
`examples/ethernet/basic` reference exactly. Event-data pointer lifetime
was also checked: `ip_event_handler` copies the small
`esp_netif_ip_info_t` struct by value before returning, so nothing reads
event-loop-owned memory after the callback exits. None of these were the
root cause; the most probable root cause is simply **too much stack-hungry
work (ioctl calls + multi-line logging) inside a handler that shares an
already-small, already-partially-used task stack with ESP-IDF's own
internal handler for the same event.**

### Fix

`eth_event_handler`/`ip_event_handler` now do the minimum possible: record
*that* an event happened (a few `volatile bool` flags, one small struct
copy for the IP event) and return immediately — no `esp_eth_ioctl()`
calls, no logging, inside either handler. All of the actual
`esp_eth_ioctl()` calls and every `ESP_LOGI()` call that used to run
inside them now happen in `pocketlan_eth_service()`
(`components/ethernet/pocketlan_eth.c`), which `main.c`'s existing 1 Hz
loop polls — i.e. on the **main task's** stack
(`CONFIG_ESP_MAIN_TASK_STACK_SIZE`, 3584 bytes by default), which is not
shared with any ESP-IDF-internal event handler. This follows Espressif's
own documented guidance that event handlers should do minimal work and
hand off anything non-trivial elsewhere — it does not just paper over the
symptom by enlarging `sys_evt`'s stack.

A temporary diagnostic, gated behind `CONFIG_POCKETLAN_ETH_EVENT_STACK_DIAG`
(default **on**), calls `uxTaskGetStackHighWaterMark(NULL)` at the end of
each (now-minimal) handler and logs the lowest value ever seen once it
changes. `uxTaskGetStackHighWaterMark()` itself is a cheap FreeRTOS
bookkeeping call, not a `printf`-family call, so it's safe to use directly
inside the handler where `ESP_LOGI()` was not. Because it reports the
*lowest-ever* remaining stack for the task since boot, a single call here
retroactively reveals how close to the edge things got even during the
ESP-IDF-internal glue handler's own work, not just this handler's. **This
diagnostic has not yet been observed on real hardware** — the fix above
is built and ready to flash, but the actual high-water-mark numbers this
prints are not yet known; see `docs/TEST_PLAN.md`.

### What was explicitly ruled out, and why

- **Not the fix:** blindly raising `CONFIG_ESP_SYSTEM_EVENT_TASK_STACK_SIZE`
  without changing the handlers. That would likely make the symptom go
  away but leaves the actual problem (heavy work on a shared, small,
  partially-already-used task stack) in place for the next handler added
  later, and the task explicitly asked not to do this.
- **Not a format-string bug** — checked line by line against real headers.
- **Not a dangling-pointer bug** — event data is copied by value before
  the handler returns, never referenced afterward.
- **Not (as far as could be determined without ESP-IDF source
  instrumentation rights) a bug in ESP-IDF's own netif-glue handler** —
  it's included in the stack-budget analysis above as context (it runs
  first and isn't free), but this project doesn't patch vendor code; the
  actionable fix is entirely on this project's side of the shared stack
  budget.

### Round 2 (2026-08-11, second hardware test): crash persisted after handler minimization

The handler-minimization fix above was flashed and tested. Progress:
link-up now succeeds and correctly reports **100 Mbps / Full Duplex**
(the IP101 is a 10/100 PHY, so 100 Mbps is the expected maximum on this
board — this is a real, correct hardware result, not a limitation of the
fix). But the *same* crash signature reproduces immediately after
link-up: `Guru Meditation Error: Core 0 panic'ed (Stack protection
fault). Detected in task "sys_evt"`, backtrace again in `_vfprintf_r`.

**The diagnostic added in round 1 fired before the crash** and reported:
`sys_evt min free stack seen so far: 2156 bytes (2156 words)`. That
"bytes (words)" phrasing is confusing but is not, on its own, a logic
bug: verified against the actual installed FreeRTOS port header
(`components/freertos/FreeRTOS-Kernel-SMP/portable/riscv/include/freertos/portmacro.h`,
`#define portSTACK_TYPE uint8_t`), `StackType_t` is **one byte** on
ESP32-P4's RISC-V port (unlike the classic Xtensa ESP32, where it's
4 bytes) — so `uxTaskGetStackHighWaterMark()`'s return value already *is*
a byte count on this chip, and the "words" figure was a redundant,
misleadingly-labeled duplicate of the same number. Fixed: the diagnostic
now reports bytes only (see the code comment in `pocketlan_eth.c` for the
full explanation, including why the multiply-by-`sizeof(StackType_t)` is
kept in the code for portability even though it's a no-op on this port).

**Given our own handlers were already proven minimal, where does the
remaining stack pressure at link-up come from?** Traced the actual
call path in the installed ESP-IDF for the `ETHERNET_EVENT_CONNECTED`
event:

```
event dispatch (sys_evt)
  -> eth_action_start/_connected (esp_eth_netif_glue.c, registered
     before this project's handler)
       -> esp_eth_ioctl() [[shallow]]
       -> esp_netif_set_link_speed() [[shallow]]
       -> esp_netif_action_connected() (esp_netif_handlers.c)
            -> esp_netif_up()            -- _RUN_IN_LWIP_TASK macro
            -> esp_netif_dhcpc_get_status()
            -> esp_netif_dhcpc_start()   -- _RUN_IN_LWIP_TASK_IF_SUPPORTED
  -> this project's (now-minimal) eth_event_handler
```

`esp_netif_up()` and `esp_netif_dhcpc_start()` both resolve to
`esp_netif_lwip_ipc_call()` (`components/esp_netif/lwip/esp_netif_lwip.c`),
which — when not already called from lwIP's own task — marshals a small
message and calls `tcpip_send_msg_wait_sem()`, blocking on a semaphore
while the *actual* deep DHCP/lwIP work runs on lwIP's separate `"tiT"`
task (its own, larger 3072-byte stack, `CONFIG_LWIP_TCPIP_TASK_STACK_SIZE`
— confirmed in the generated `sdkconfig`). So the single deepest,
heaviest DHCP packet-building code does **not** run on `sys_evt`.

What *does* run on `sys_evt` for this one event, all before this
project's own (already-minimal) handler even gets a turn, is still a
real, multi-level, entirely vendor-owned call chain: ioctl → netif
link-speed update → `esp_netif_action_connected()` → **two separate**
IPC call/wait round trips, each building its own message struct and
going through the event/semaphore machinery. That is evidenced,
non-speculative stack pressure this project cannot shrink further from
application code — the only remaining lever is the shared task's stack
budget itself.

### Stack-size increase (2026-08-11): CONFIRMED on hardware

`CONFIG_ESP_SYSTEM_EVENT_TASK_STACK_SIZE` raised from the ESP-IDF default
(**2304 bytes**, unchanged since the original Xtensa ESP32, no
ESP32-P4/RISC-V-specific bump exists in `components/esp_system/Kconfig`)
to **4096 bytes**, in `sdkconfig.defaults` (see the comment block there
for the full justification chain). This was made as a
**hardware-evidenced diagnostic step**, only after:

1. This project's own handlers were reduced to the minimum possible
   (round 1 fix, unchanged, still in place), and
2. The crash was shown to persist anyway on real hardware, and
3. The remaining stack-consuming call chain was traced to vendor code
   (`esp_netif_action_connected()` and its two IPC round trips) that
   this project does not patch.

**Confirmed on real hardware the same day.** Reflashed with the
4096-byte stack: boot → link-up → DHCP completed with no crash, and the
diagnostic itself supplied direct numeric proof of the original root
cause rather than just an absence of symptoms. Two readings from the same
boot, both from `pocketlan_eth_service()`'s `[diag]` log line:

| Point in sequence | `sys_evt` free stack |
|---|---|
| Immediately after link-up (`ETHERNET_EVENT_CONNECTED` processed) | 3948 bytes |
| Immediately after DHCP completes (`IP_EVENT_ETH_GOT_IP` processed) | 1468 bytes |

The lowest of the two, 1468 bytes, is the new confirmed low-water mark
for the whole boot-to-DHCP sequence, meaning **peak usage was
4096 − 1468 = 2628 bytes** — 324 bytes more than the old 2304-byte
budget. That is not "cutting it close"; the old configuration was
mathematically certain to overflow at that exact point in the sequence,
which matches exactly where the round-1 and round-2 crashes both
occurred (link-up / DHCP-adjacent processing). This closes the loop from
theory (traced call chain) to hard measurement.

Retested a second time via cable disconnect/reconnect (Link DOWN → Link
UP → DHCP re-acquiring the same address) with no crash, confirming the
fix holds across a second link transition, not just the first boot.

Per the task instructions, this was deliberately not the first move —
see "What was explicitly ruled out" above for the round-1 reasoning that
remains valid; it simply stopped being sufficient on its own once round
2's evidence came in, and is now hardware-confirmed rather than assumed.

## Raw Layer-2 frame reception (Phase 2)

ESP-IDF exposes exactly one supported mechanism for user code to receive
raw Ethernet frames by EtherType while the TCP/IP stack keeps running
normally: **ESP-NETIF L2 TAP** (`esp_vfs_l2tap.h`, gated by
`CONFIG_ESP_NETIF_L2_TAP`). It is a VFS character-device-style interface:
`open("/dev/net/tap", ...)`, bind the fd to a specific driver/interface via
`ioctl(fd, L2TAP_S_DEVICE_DRV_HNDL, eth_handle)`, set an EtherType filter
via `ioctl(fd, L2TAP_S_RCV_FILTER, &ethertype)`, then `read()` complete
frames.

Espressif's own documentation is explicit that L2TAP is designed for
**non-IP protocols the stack doesn't otherwise handle** (their own example
is PTP) and *discourages* filtering EtherTypes that lwIP normally owns
(IPv4 `0x0800`, ARP `0x0806`) because the documented coexistence behavior
for that case is unclear/"not recommended in standard use cases" — i.e. it
risks diverting that traffic away from lwIP and breaking DHCP.

Given that, this project's L2TAP usage is scoped to exactly one EtherType:

- **LLDP `0x88CC`** — a dedicated FreeRTOS task
  (`lldp_capture_task` in `pocketlan_eth.c`) opens one L2TAP fd filtered to
  `0x88CC` and blocks on `read()`. This is the textbook, vendor-endorsed
  use case for L2TAP and does not touch any lwIP-owned traffic.

### EtherType counters (Phase 2 requirement)

The task asks for RX counters split by EtherType (ARP / IPv4 / IPv6 / LLDP
/ Other). Given the L2TAP caveat above, this project does **not** open
additional L2TAP filters for ARP/IPv4/IPv6 — that would risk exactly the
DHCP breakage the vendor docs warn about, and Phase 1 (DHCP) is explicitly
in scope, so link stability wins over stat precision here.

Instead:

- **LLDP**: exact count, incremented once per frame delivered to the L2TAP
  fd (`pocketlan_eth_stats_t.rx_lldp`).
- **ARP / IPv4 / IPv6**: read from lwIP's own built-in instrumentation
  (`CONFIG_LWIP_STATS`, `lwip/stats.h`, the global `lwip_stats` struct —
  `lwip_stats.etharp.recv`, `lwip_stats.ip.recv`, `lwip_stats.ip6.recv`).
  This counts frames of that type *delivered to and accepted by the IP
  stack*, which is a very close proxy for "frames of that EtherType
  received" without touching the raw driver path at all.

**HARDWARE VERIFIED (2026-08-11):** connected to a real router (Telekom
Speedport), the ARP/IPv4/IPv6 counters were observed monotonically
incrementing across three periodic 30-second samples (ARP 20→38→51, IPv4
11→21→29, IPv6 3→3→3) — confirming this counting path is genuinely live
against real traffic, not just present in the build. LLDP stayed at 0
throughout, which is the expected, correct result for a router not
confirmed to transmit LLDP on that port (not a failure of the counting
path — see `docs/TEST_PLAN.md`).

### Known limitation: no total "RX Frames" / "Other" counter

Neither of the two mechanisms above gives a true total-frames-received or
"everything else" counter — L2TAP only sees what it's explicitly filtered
for, and lwIP stats only count what lwIP itself processes. Getting a real
total would require intercepting the driver's own input path
(`esp_eth_update_input_path()` and re-implementing the pass-through to
`esp_netif`'s glue callback), which this spike deliberately does not do:
it is more invasive, its exact semantics could not be independently
verified against a real ESP-IDF checkout in the environment this project
was authored in (see `docs/TEST_PLAN.md`), and getting it wrong risks
breaking the IP stack for the sake of a nice-to-have statistic. The probe
prints ARP/IPv4/IPv6/LLDP counts and says explicitly that total/"Other"
is not measured, rather than fabricating a number.

If this becomes a real requirement later, the two realistic paths are:
(a) verify and adopt `esp_eth_update_input_path()` against the actual
target ESP-IDF version, or (b) accept the L2TAP DHCP risk and validate it
empirically on hardware with a controlled test (short DHCP lease, watch
for renewal failures) before trusting it in the field.

## LLDP RX Investigation (2026-08-11) — RESOLVED, root cause confirmed on hardware

**Outcome: root cause found and fixed.** This section originally started
as pure source analysis (no code changed) to establish the most probable
cause before touching anything, per the task's explicit
investigate-before-fix sequencing. That analysis pointed to the ESP32-P4
EMAC's hardware multicast filter; the resulting one-line diagnostic test
was implemented, built, flashed, and **confirmed** on real hardware
against a physical Zyxel GS1900-8 — see "CONFIRMED FIX" below for the
actual LLDP data received. The section is kept in its original
investigative form (with later status updates layered in) as a record of
how the conclusion was reached, not rewritten in hindsight.

### Observed hardware behavior

**HARDWARE VERIFIED:** link up, 100 Mbps/Full Duplex, DHCP, and
monotonically-increasing ARP/IPv4/IPv6 RX counters, connected first to a
router and then to a physical Zyxel GS1900-8 with LLDP Tx/Rx enabled
globally and on all 8 ports (SN/PD/SD/SC/MP/MA optional TLVs enabled).
`LLDP: 0` in both cases, across multiple 30 s statistics periods on the
GS1900. `"LLDP L2TAP capture ready (EtherType 0x88CC)"` is printed at
boot in both cases, confirming the L2TAP registration/bind/filter ioctl
sequence completes without error on real hardware (if either ioctl had
failed, the code returns early and that line is never reached — see
`pocketlan_eth.c`, `lldp_capture_task()`).

**NOT TESTED:** an independent packet capture directly at the GS1900
port connected to the ESP32 (no second physical machine with Wireshark/
tcpdump available at the switch port at the time of writing). A prior
attempt to prove LLDP transmission end-to-end using an Ubuntu VM +
`lldpd` behind a Proxmox bridge confirmed LLDP is generated and visible
on the VM's own interface, but the frame did not reach the bridge's
uplink — inconclusive for this investigation (that's a virtual-bridge
multicast-filtering behavior, unrelated to the ESP32 or this codebase),
and does **not** prove or disprove anything about the ESP32's receive
path.

### RX path

Traced through the actual installed source, function by function:

```
wire (RMII)
  -> IP101 PHY (analog/PCS only - no MAC-address awareness; ruled out
     structurally, PHYs do not filter by destination address, only the
     MAC block below can)
  -> ESP32-P4 internal EMAC (DesignWare-GMAC-derived core)
       - DMA descriptor engine accepts/rejects frames based on the MAC's
         own Address Filter Module (AFM) BEFORE any descriptor is even
         populated for software to see
  -> emac_esp32_rx_task() (components/esp_eth/src/mac/esp_eth_mac_esp.c)
       - purely a consumer: pulls whatever the DMA already accepted,
         zero additional EtherType/DA filtering in software - VERIFIED
         FROM SOURCE, read line by line
  -> emac->eth->stack_input_info(...)
  -> eth_input_to_netif() (esp_eth_netif_glue.c)
       -> esp_vfs_l2tap_eth_filter_frame() (only if CONFIG_ESP_NETIF_L2_TAP,
          which is set)
       -> esp_netif_receive() for anything L2TAP didn't consume
  -> L2TAP: compares ntohs(frame EtherType) against our registered
     filter (esp_vfs_l2tap.c) -> delivers matching frames to our fd
  -> lldp_capture_task() read() -> pocketlan_probe_on_lldp_frame()
```

**Answering the task's specific RX-path questions:**

- **Does esp_eth see arbitrary EtherTypes in general? VERIFIED FROM
  SOURCE: yes.** `emac_esp32_rx_task()` has no EtherType-based logic at
  all; it forwards whatever frame the hardware DMA handed it, unconditionally.
- **Is there a filter before esp_netif? VERIFIED FROM SOURCE: yes, but
  not a software one — the ESP32-P4 EMAC's own hardware Address Filter
  Module (AFM), which runs before the DMA even queues a descriptor for
  software.** See next section.
- **Are unknown EtherTypes dropped in software? VERIFIED FROM SOURCE:
  no.** Nothing in `esp_eth`/`esp_netif`/L2TAP drops a frame because its
  EtherType is unrecognized; L2TAP's filter is purely *selective*
  (delivers only matching frames to a given fd), not *exclusionary* for
  frames nobody asked for — those simply go to `esp_netif_receive()`
  instead (see `eth_input_to_netif()` above) and are handled or dropped
  by the IP stack there, not discarded silently before any code sees them.
- **Are IEEE link-local multicast addresses handled specially? VERIFIED
  FROM SOURCE: yes, at the hardware MAC level — this is the crux of the
  finding below.**

### ESP32-P4 MAC filtering — VERIFIED FROM SOURCE

Read directly from the actually-installed ESP-IDF v5.5.5:
`components/hal/esp32p4/include/hal/emac_ll.h`,
`components/soc/esp32p4/register/hw_ver1/soc/emac_mac_struct.h`, and
`components/hal/emac_hal.c`. This SoC's EMAC is a DesignWare-GMAC-derived
core with a **MAC Frame Filter register (`gmacff`)** — the same family of
IP used in STM32 and many other SoCs, well-documented, not
ESP32-specific folklore.

**The default filter configuration ESP-IDF itself programs at MAC init**
(`emac_hal_init_mac_default()`, `components/hal/emac_hal.c:92`, called
unconditionally by the MAC driver's `init()` — this is not a Kconfig
option, it's hardcoded):

| Filter bit | Set to | Register field doc (quoted verbatim from `emac_mac_struct.h`) |
|---|---|---|
| Promiscuous mode | **disabled** | — |
| Receive-all | **disabled** | "passes only those frames ... that pass the SA or DA address Filter" |
| Broadcast frames | **passed** | dbf=0: "AFM module passes all received broadcast Frames" |
| Pass-all-multicast (PAM) | **not set (left at hardware reset default, effectively disabled)** — no call to `emac_ll_pass_all_multicast_enable(..., true)` anywhere in the default init path | "all received frames with a multicast destination address ... are passed" (only when PAM=1) |
| Perfect-filter address slots | **only slot 0 programmed (our own station MAC)**; up to 8 additional slots exist (`EMAC_LL_MAX_MAC_ADDR_NUM`) but nothing in `esp_eth`/`esp_netif`/this project's code populates one for `01:80:C2:00:00:0E` | — |
| Hash filter | **does not exist on this SoC** — grepped the entire `hal/esp32p4` and `soc/esp32p4` register headers for any hash-table filter register; none found. Only PAM (all-or-nothing) or the 8 perfect-filter slots are available for multicast. | — |

`01:80:C2:00:00:0E` (the LLDP nearest-bridge multicast address) has its
I/G (multicast) bit set. With PAM off, receive-all off, promiscuous off,
and no perfect-filter slot programmed for it, **the DesignWare AFM's
documented behavior is to drop such a frame before it is ever queued to
a DMA receive descriptor** — i.e. before `emac_esp32_rx_task()`,
`esp_eth`, `esp_netif`, or L2TAP ever get a chance to see it. This is
consistent with, and fully explains, every observed data point:

- **ARP** is carried by broadcast frames (`FF:FF:FF:FF:FF:FF`) for
  requests, which pass unconditionally (`dbf`/broadcast is on) —
  explains the high, steadily-climbing ARP count.
- **IPv4** unicast to our own station address passes via the always-on
  perfect-filter slot 0 (our own MAC) — explains the IPv4 count.
- **IPv6's small but nonzero count** is explained *without contradicting
  this hypothesis*: IPv6 multicast (NDP/MLD, addresses like
  `33:33:xx:xx:xx:xx`) is delivered to the driver via the exact same
  `ETH_CMD_ADD_MAC_FILTER` perfect-filter mechanism — but lwIP's own MLD
  code calls this automatically, per specific IPv6 multicast group,
  when the IPv6 stack joins that group. Nothing analogous exists for
  `01:80:C2:00:00:0E` anywhere in `esp_netif`/lwIP, because it is not an
  IP-derived multicast address at all — it is a pure Layer-2, IEEE
  802.1D-reserved address with no meaning to the IP stack, so nothing in
  the existing stack has ever had a reason to ask the driver to accept
  it.
- **LLDP: 0** despite a correctly-initialized L2TAP filter is exactly
  the predicted outcome if the frame never survives the hardware AFM
  stage to begin with.

The `ETH_CMD_ADD_MAC_FILTER` mechanism that *would* solve this already
exists, is already wired end-to-end (`esp_eth_ioctl()` →
`esp_eth_mac_t.add_mac_filter` → `emac_esp32_add_mac_filter()` →
`emac_hal_add_addr_da_filter_auto()`, `esp_eth_mac_esp.c:184`), and is
already proven working in this exact build (it's the same mechanism
lwIP's MLD code uses for the IPv6 multicast addresses that are already
being received correctly) — see "Proposed diagnostic test" below.

### esp_eth behavior

**VERIFIED FROM SOURCE**, see "RX path" above:
`emac_esp32_rx_task()`/`emac_esp32_receive()` apply no EtherType or
destination-address filtering in software; they forward whatever the
hardware DMA already accepted. `esp_eth`'s ioctl surface (`esp_eth.c`)
exposes `ETH_CMD_S_PROMISCUOUS`, `ETH_CMD_S_ALL_MULTICAST`, and
`ETH_CMD_ADD_MAC_FILTER`/`ETH_CMD_DEL_MAC_FILTER`, all wired through to
real, non-stub `esp_eth_mac_esp.c` implementations for the ESP32-P4
internal EMAC (no `#ifdef` exclusion found for this target).

### L2TAP behavior

**VERIFIED FROM SOURCE**, against `components/esp_netif/vfs_l2tap/esp_vfs_l2tap.c`
(826 lines, read in full for the relevant paths) — the exact items the
task asked to double-check, checked against the real implementation
rather than assumed correct because it compiles:

- **Endianness of the EtherType filter — no bug found.** `L2TAP_S_RCV_FILTER`
  stores the caller's value verbatim, in host byte order
  (`s_l2tap_sockets[fd].ethtype_filter = *new_ethtype_filter;`, line 533,
  no `htons()`/`ntohs()` applied on the *store* path). The *compare*
  path, `esp_vfs_l2tap_eth_filter_frame()`, does
  `uint16_t eth_type = ntohs(eth_header->type);` (line 226) before
  comparing against the stored filter — i.e. the wire-order bytes are
  converted to host order for comparison, and the API expects the filter
  value in host order too. This project passes `0x88CCu` directly with
  no manual `htons()` (`POCKETLAN_LLDP_ETHERTYPE` in `pocketlan_eth.c`)
  — **matches the expected convention exactly.**
- **Expected data type — matches.** `L2TAP_S_RCV_FILTER` reads
  `va_arg(args, uint16_t *)`; this project passes `&ethertype` where
  `ethertype` is `uint16_t`.
- **Order of ioctl calls — matches, and is enforced by the
  implementation, not just convention.** `L2TAP_S_RCV_FILTER`'s handler
  explicitly checks `if (s_l2tap_sockets[fd].driver_handle == NULL) { errno = EACCES; ...}`
  (line 515) — the filter *cannot* be set before
  `L2TAP_S_DEVICE_DRV_HNDL`/`L2TAP_S_INTF_DEVICE` binds the fd to a
  driver. This project calls `L2TAP_S_DEVICE_DRV_HNDL` first, then
  `L2TAP_S_RCV_FILTER` — correct order. Since both calls' return values
  are checked and logged as errors on failure, and the
  `"LLDP L2TAP capture ready"` log line was actually observed on
  hardware, both ioctls are confirmed to have **actually succeeded on
  the real device**, not just "look correct in source."
- **Binding to the correct `esp_eth_handle_t` — matches.**
  `L2TAP_S_DEVICE_DRV_HNDL` stores the passed handle verbatim
  (`s_l2tap_sockets[fd].driver_handle = set_driver_hdl;`). This project
  passes `s_eth_handle`, the exact same handle returned by
  `esp_eth_driver_install()` and later passed to
  `esp_eth_new_netif_glue(s_eth_handle)` — which is the handle
  `eth_input_to_netif()` receives and forwards into
  `esp_vfs_l2tap_eth_filter_frame(eth_handle, ...)`. Same value
  throughout; no handle mismatch.
- **`read()` blocking behavior — matches intent.** The fd is opened with
  `O_RDONLY` (no `O_NONBLOCK`), so `read()` blocks until a matching frame
  arrives, which is the intended design for a dedicated capture task.
- **Filter conflicts — not applicable.** Only one fd is ever opened by
  this project for EtherType `0x88CC`; the "already used by another
  socket" check (line 522-530) cannot trigger here.
- **Is `0x88CC` even supported over this path at all? Yes — VERIFIED
  FROM SOURCE.** The filter comparison in `esp_vfs_l2tap_eth_filter_frame()`
  has no allow-list of EtherTypes; any value greater than
  `ETH_IEEE802_3_MAX_LEN` (0x05DC) is treated as a protocol
  identifier and compared directly, with no special-casing that would
  exclude `0x88CC`.

**Conclusion: no bug was found in this project's L2TAP usage.** Every
mechanism the task asked to double-check was traced to the actual
`esp_vfs_l2tap.c` implementation and found correct, both statically and
(for the two ioctl calls) dynamically confirmed successful on real
hardware via the "ready" log line.

### Promiscuous mode — analysis only, NOT enabled

Per the task's explicit instruction, this was analyzed but **not turned
on**.

- **Would it bypass the suspected MAC filter?** Yes — per the DW GMAC
  register documentation, the promiscuous bit, when set, causes the
  Address Filter Module to pass all received frames regardless of DA,
  overriding PAM/perfect-filter/hash-filter/broadcast settings entirely.
  If the hypothesis above is correct, enabling it would make
  `LLDP: 0` become nonzero immediately.
- **API in ESP-IDF v5.5.5:** `esp_eth_ioctl(handle, ETH_CMD_S_PROMISCUOUS, &enable)`,
  a common (non-vendor-specific) ioctl command, `bool` argument.
- **Does it work on the ESP32-P4 EMAC?** Yes, confirmed wired to a real
  (non-stub) implementation: `emac_esp32_set_promiscuous()` →
  `emac_hal_set_promiscuous()` → `emac_ll_promiscuous_mode_enable()`, no
  target exclusion found.
- **Side effects:** every frame on the wire reaching this port — not
  just this switch's own traffic but (depending on switch behavior) any
  frame the GS1900 forwards to this port at all — would now reach
  `esp_eth`'s software RX path, increasing CPU load and requiring this
  project's own EtherType dispatch (currently only lwIP + the one L2TAP
  filter) to correctly ignore everything it doesn't care about. It would
  also start delivering the IEEE-reserved control-plane addresses in the
  whole `01:80:C2:00:00:00`–`0F` range (STP, other 802.1 protocols, real
  PAUSE frames), not just LLDP.
- **Diagnostic vs. permanently useful for PocketLAN?** As a one-shot
  *diagnostic* it would be maximally informative (confirms or refutes H1
  in one step) but is broader than necessary and not the right permanent
  configuration — a probe whose whole purpose is passive, targeted L2
  observation should prefer the minimal, targeted fix (a single
  additional perfect-filter entry, see below) over an always-on
  promiscuous mode that also picks up STP and other unrelated
  reserved-multicast traffic PocketLAN doesn't need.

### Hypotheses — RESOLVED 2026-08-11

**H1 confirmed, all others resolved.** Kept below for the record of how
the investigation actually converged (see "CONFIRMED FIX" above for the
hardware evidence):

| # | Hypothesis | Status after this investigation |
|---|---|---|
| **H1** | ESP32-P4 EMAC hardware drops LLDP before `esp_eth` sees it (no PAM, no perfect-filter entry for `01:80:C2:00:00:0E`) | **CONFIRMED — HARDWARE VERIFIED.** Adding exactly the one predicted filter entry, and nothing else, turned `LLDP: 0` into real, correctly-parsed LLDP data from the GS1900-8. This is the root cause. |
| H0 | GS1900 isn't actually transmitting LLDP out that specific port | **Disproven** — by the same evidence as H1's confirmation: the switch was sending LLDP all along, it just never reached software until the hardware filter was corrected. |
| H2 | `esp_eth` (driver/RX task) further filters or drops the frame | **Ruled out** by direct, line-by-line source reading of `emac_esp32_rx_task()`/`emac_esp32_receive()` — no EtherType/DA logic exists in that layer at all. Confirmed consistent with the successful outcome. |
| H3 | This project's L2TAP configuration is wrong (endianness, ioctl order, binding, etc.) | **Ruled out** — every mechanism checked against the real `esp_vfs_l2tap.c` implementation, all correct. Confirmed: once frames reached this layer, they were delivered correctly with no further changes needed. |
| H4 | This project's LLDP reader/parser is wrong | **Ruled out — hardware confirmed correct.** The existing, previously host-untested `components/lldp` parser correctly decoded a real LLDPDU from the GS1900-8 (Chassis ID, System Name, System Description, Port ID, Management Address, TTL, PVID all extracted correctly; the empty Port Description was correctly represented as absent, not as a parsing failure) with zero parser changes. |

### CONFIRMED FIX — HARDWARE VERIFIED 2026-08-11

**H1 is confirmed. This is no longer a diagnostic test; it is a
necessary, permanent part of the LLDP RX path**, not optional or
removable. Reflashed with this change and connected to the physical
Zyxel GS1900-8: a real LLDP frame was received, passed through L2TAP,
and correctly decoded by the existing (previously host-untested)
`components/lldp` parser, end to end, with no further code changes.
Observed console output:

```
Chassis ID:          30:bd:13:f9:da:23
System Name:         GS1900
System Description:  GS1900-8
Port ID:             1
Management Address:  192.168.2.212
TTL:                 120 seconds
PVID:                1
```

(`Port Description` was empty/absent — correctly handled as "not
present" by the parser; this reflects the switch simply not sending a
Port Description TLV with meaningful content, not a parsing defect.)

This is the project's actual, stated success criterion (see the task
brief: "GS1900-8 → LLDP → ESP32 → System Name + Port ID") and it is now
genuinely met on real hardware — not assumed, not simulated. `Port ID: 1`
in particular is exactly the "which switch, which port" information
PocketLAN exists to surface.

**Root-cause confirmation, not just symptom relief:** before this filter
entry, `LLDP: 0` against the same GS1900-8 with the same LLDP
configuration; after adding exactly the one hardware filter entry
predicted by the source-level analysis above — and nothing else — LLDP
frames arrive. That is about as close to a controlled experiment as this
kind of hardware investigation gets: one variable changed, predicted
outcome observed. H0 (switch not sending) is now conclusively ruled out
by the same evidence that confirms H1.

Original implementation details, still accurate, kept below for the
record:

Implemented in `components/ethernet/pocketlan_eth.c`,
`pocketlan_eth_init()`, immediately after `esp_eth_ioctl(s_eth_handle, ETH_CMD_G_MAC_ADDR, s_mac)`
and before `esp_eth_new_netif_glue()` / `esp_netif_attach()` /
`esp_eth_start()` — i.e. after `esp_eth_driver_install()` has run
`mac->init()` (which is what actually programs the default MAC Frame
Filter and is only executed as part of that call —
`components/esp_eth/src/mac/esp_eth_mac_esp.c`, `emac_esp32_init()`), and
before the driver ever starts receiving, so the filter entry is active
from the very first frame:

```c
static const uint8_t LLDP_MCAST_MAC[6] = {0x01, 0x80, 0xC2, 0x00, 0x00, 0x0E};
esp_err_t lldp_filter_err = esp_eth_ioctl(s_eth_handle, ETH_CMD_ADD_MAC_FILTER, (void *)LLDP_MCAST_MAC);
if (lldp_filter_err == ESP_OK) {
    ESP_LOGI(TAG, "LLDP multicast MAC filter installed (01:80:C2:00:00:0E)");
} else {
    ESP_LOGE(TAG, "LLDP multicast MAC filter install FAILED: %s (LLDP RX test is not valid until this succeeds)",
             esp_err_to_name(lldp_filter_err));
}
```

The `(void *)` cast on a `const` array matches the exact pattern
ESP-IDF's own `esp_eth_netif_glue.c` (`eth_set_mac_filter()`) already
uses for this same ioctl — not an invented pattern.

**On failure, `pocketlan_eth_init()` deliberately does not abort** (no
`ESP_ERROR_CHECK()`) — link-up and DHCP are already hardware-verified
working and must not be put at risk by a diagnostic multicast-filter call
failing. The failure is instead surfaced loudly via `ESP_LOGE()`
(including the concrete `esp_err_t` name), specifically so that a
subsequent `LLDP: 0` reading can never be mistaken for "the filter
theory was wrong" when the filter was actually never installed in the
first place.

**No other changes were made** — L2TAP, the LLDP parser, DHCP, the
ETH/IP event handlers, the `sys_evt` stack size, PHY/RMII configuration,
and the existing RX statistics are all byte-for-byte unchanged from the
last hardware-verified build.

### Why this specific test, and not a counter (background/rationale)

**Why a generic RX/multicast/EtherType *counter*, as initially considered
per the task's item 4, would not actually distinguish these hypotheses:**
any counter placed in `esp_eth`, `esp_netif`, or L2TAP is *downstream* of
the hardware AFM. If H1 is correct, the frame never reaches any of those
layers at all — such a counter would read exactly the same (zero) whether
H0 or H1 is true. Only a change that affects what the **hardware filter
itself** admits can discriminate between "never sent" and "sent but
dropped in hardware."

The test implemented above (see previous section for the actual code and
its exact placement) was chosen because it can discriminate the
hypotheses, unlike a passive counter. Why it's the right minimal step,
not "just a fix in disguise":

- It **adds** exactly one entry to the existing 8-slot perfect filter;
  it does not disable, remove, or alter any already-verified-working
  filter behavior (broadcast, own-unicast, or the IPv6 MLD entries lwIP
  already manages).
- It uses the **same driver mechanism** already proven working on this
  exact hardware for IPv6 multicast — not new, unverified code.
- It is **fully reversible** (`ETH_CMD_DEL_MAC_FILTER` with the same
  address) and touches nothing about link/DHCP/L2TAP setup.
- The outcome is **unambiguous**: if `LLDP` goes from 0 to nonzero after
  this one change (with the GS1900 still configured as it is), H1 is
  confirmed and this line becomes the permanent fix. If `LLDP` remains 0
  even after this, H1 is disproven for this specific mechanism and
  attention should shift to H0 (arrange an independent capture at the
  GS1900 port) or a closer look at whether some other filter stage was
  missed.

Implemented and build-verified as of 2026-08-11 (see previous section) —
awaiting the actual hardware test to confirm or refute H1.
