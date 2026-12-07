# ESPHome Xiaomi Light Bar (MJGJD01YL)

One ESPHome external component for an ESP32-C3 + nRF24L01(+) to control the
**Xiaomi Mi Computer Monitor Light Bar MJGJD01YL** and locally forward its stock
2.4 GHz remote. **MJGJD02YL / 1S (BLE) is not supported.**

The nRF24 driver is built into `xiaomi_lightbar`; there is no separate `nrf24`
component or YAML section.

## Hardware

| nRF24L01+ | ESP32-C3 |
| --- | --- |
| VCC | 3.3 V, never 5 V |
| GND | GND |
| CE | GPIO4 |
| CSN | GPIO10 |
| SCK | GPIO6 |
| MOSI | GPIO7 |
| MISO | GPIO5 |
| IRQ | Not connected (not required) |

Use short wires and a 10 µF plus a 100 nF capacitor across VCC/GND at the radio.
PA/LNA modules may need a separate regulated 3.3 V supply with a shared ground.

## Installation

```yaml
external_components:
  - source:
      type: git
      url: https://github.com/ShellWen/esphome-xiaomi-lightbar-ng
      ref: main
    components: [xiaomi_lightbar]

spi:
  clk_pin: GPIO6
  mosi_pin: GPIO7
  miso_pin: GPIO5

xiaomi_lightbar:
  id: lightbar_hub
  cs_pin: GPIO10
  ce_pin: GPIO4
  data_rate: 4MHz
  pa_level: MAX

light:
  - platform: xiaomi_lightbar
    name: "Monitor Light Bar"
    xiaomi_lightbar_id: lightbar_hub
    serial: 0xABCDEF

event:
  - platform: xiaomi_lightbar
    name: "Light Bar Remote"
    xiaomi_lightbar_id: lightbar_hub
    serial: 0x123456
    forward_to: 0xABCDEF

button:
  - platform: xiaomi_lightbar
    name: "Light Bar Pair"
    xiaomi_lightbar_id: lightbar_hub
    serial: 0xABCDEF
    type: pair
```

See [example.yaml](example.yaml) for the complete ESP32-C3 configuration.

## Finding the remote serial

Flash the config, press/turn a remote, and watch the log:

```
[I][xiaomi_lightbar]: Action from unknown serial 0x7B7E12 (command 0x01). ...
```

Add an `event` with that serial. `serial` and `forward_to` are 24-bit values.
`forward_to` must differ from the remote serial and must match the `light`
serial for local state tracking.

## Pairing

The bar only accepts its paired remote. Power-cycle the bar and, within its
10-second window, long-press the stock remote while close to the bar, or press
the `pair` button (it sends the same RESET command). After pairing the proxy's
serial, the stock remote no longer controls the bar directly; the proxy forwards
it instead.

## Entities

### Hub options

| Key | Default | Meaning |
| --- | --- | --- |
| `channel` | `68` | RF channel (2406/2015/2043/2068 MHz are the observed ones) |
| `pa_level` | `MAX` | `MIN`, `LOW`, `HIGH`, `MAX` |
| `tx_repeats` | `12` | Target locally completed copies; non-power commands may yield after 4 copies. This also bounds local failures per job. |
| `tx_interval` | `5ms` | Minimum interval between attempt starts (55 ms from first to last start for 12 copies at ideal cadence) |
| `high_frequency_polling` | `true` | Drain RX FIFO on every ESPHome loop tick instead of waiting 16 ms |

Power toggles (`0x01`) start without waiting for the rest of the burst. They send at least 20 copies
of the same sequence at intervals of at least 10 ms, even when calibration or another toggle is
queued. Larger configured repeat counts and intervals still apply. At defaults the first and last
attempts span about 190 ms; the radio listens between copies. A local failure budget can still end
the burst early, and the lamp sends no acknowledgement.

SPI mode is fixed to MODE0 (`data_rate: 4MHz` by default); the radio link is
fixed to 2 Mbps, 5-byte addresses (`0x533914DD1C` sync match on RX, `0x55…` on
TX), hardware CRC and auto-ACK disabled, and NO_ACK transmission.

### `light`

On/off, 16 brightness steps, and color temperature (153–370 mireds, 6500–2700 K).
The light publishes complete state: absolute brightness/temperature changes are
sent as a saturation command followed by the target step, so the bar applies the
value without intermediate visible states. State is optimistic; when the bar is
operated while the proxy is offline, the HA value drifts.

### `event`

Fires `press`, `turn_clockwise`, `turn_counterclockwise`, `press_turn_clockwise`,
`press_turn_counterclockwise`, and `hold`, plus matching `on_*` triggers. Each
rotation trigger receives the raw step count (1..15) as `x`; press/hold pass 0:

```yaml
on_turn_clockwise:
  then:
    - logger.log:
        format: "clockwise %u step(s)"
        args: [x]
```

Multiple `on_*` automations for the same action are all executed.

### `button`

| Type | Action |
| --- | --- |
| `pair` | Sends RESET for pairing |
| `resync` | Re-sends absolute brightness/temperature from the HA state |
| `toggle_internal_state` | Flips the optimistic on/off state without RF |

### `xiaomi_lightbar.send_command`

Raw templatable action for sniffer/advanced use: `id`, `serial`, `command`,
optional `options`.

## Behavior and limits

- Forwarding happens on the ESP32, not through Home Assistant. Commands are
  forwarded with their original command/options bytes after preamble and CRC
  validation and per-serial sequence deduplication.
- A full TX queue preserves its 8 accepted commands. A compatible trailing step can still merge;
  otherwise new commands are rejected with `TX queue busy`. Multi-command light writes are admitted
  together. A rejected forward still fires the remote event but does not update the linked light.
- `Local TX failed` means the radio did not report a successful transmission. Each attempt waits
  up to 5 ms for a completion flag before restoring RX. At `VERBOSE`, `RX action` identifies the
  original remote sequence, and `TX done` reports the proxy sequence and local success/failure counts.
  The two serials have independent sequence counters; neither `Queued command` nor `TX done` is a lamp ACK.
- A missing or reset radio is detected once per second and the full profile is
  restored. Reception resumes after every packet, including failed transmissions.
- The nRF24 is half-duplex: packets can be missed while transmitting, during RF
  interference, or while other components block the loop. NO_ACK completion only
  means the local transmission finished.
- HA brightness/temperature are only pushed while the bar is on. After a proxy
  reboot the state is assumed to match ESPHome's restored light state. If the power indication is
  inverted, press `toggle_internal_state` once: it corrects HA without sending another toggle.
  `resync` only recalibrates brightness and temperature.
- Not yet verified on real hardware (see below). The protocol implementation
  follows [lamperez/xiaomi-lightbar-nrf24](https://github.com/lamperez/xiaomi-lightbar-nrf24)
  and [lightbar2mqtt](https://git.pimnel.com/pim/lightbar2mqtt).

## Protocol

A frame is 17 bytes:

```
preamble 53 39 14 DD 1C 49 34 12 | serial (3) | FF | seq | command | options | CRC16
```

CRC-16 is polynomial `0x1021`, init `0xFFFE`, no reflection, no final XOR. The
radio receives the baseband bits shifted by one, so received bytes are
re-aligned before the preamble and CRC checks.

`command`/`options` form a 16-bit code whose low byte is a signed step:

| command | Meaning | options |
| --- | --- | --- |
| `0x01` | on/off toggle | ignored |
| `0x02` | color temperature | `+n` cooler, `-n` warmer |
| `0x03` | color temperature (alias) | same |
| `0x04` | brightness | `+n` brighter, `-n` dimmer |
| `0x05` | brightness (alias) | same |
| `0x06` | reset / pair | ignored |

`0xF0` (`-16`) saturates the axis and latches it; the next step in the opposite
direction applies the latched value. That is how absolute values are set without
flicker.

## Tests

Host-side ASan/UBSan smoke test with a simulated nRF24 and ESPHome light/event/
button stubs:

```sh
python3 tests/smoke.py
```

Compile check (ESP32-C3, ESP-IDF):

```sh
esphome compile tests/compile.yaml
```

## License

MIT. The nRF24L01 register definitions in `nrf24.h` retain their original MIT
copyright notice (Stefan Engelke, Greg Copeland).
