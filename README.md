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
  data_rate: 8MHz
  pa_level: LOW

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
| `pa_level` | `LOW` | `MIN`, `LOW`, `HIGH`, `MAX` |
| `tx_repeats` | `20` | Repeats per command; lower it for lower latency |
| `tx_interval` | `10ms` | Delay between repeats |
| `rx_channels` | `[channel]` | Channels to poll while receiving; e.g. `[6, 15, 43, 68]` for the stock remote's hopping sequence |

SPI mode is fixed to MODE0 and 8 MHz is recommended (`data_rate: 8MHz`); the
radio link is fixed to 2 Mbps, 5-byte addresses, hardware CRC and auto-ACK
disabled, and NO_ACK transmission.
`channel` is the lamp's channel and is always used for transmission.
`rx_channels` defaults to just that channel; listing several polls them every
3 ms while no command is being sent, which increases the chance of catching a
hopping remote at the cost of a slightly narrower window per channel. The stock
remote's channels appear in pairs (6/7, 15/16, 43/44, 68/69); if one list does
not help, try the +1 variants and single-channel lists.

The receiver listens on two pipes at once: `0xAAAAAAAAAA` with a 17-byte payload
and the bit-shifted frame used by lightbar2mqtt, and `0x533914DD1C` with a
12-byte payload that is byte-aligned (the scan scheme from lamperez). Whichever
pipe receives a valid frame first is used; no configuration is needed.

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
- Forwarded commands update the linked `light` entity without re-sending packets.
- The TX queue holds 8 commands; when full, the oldest is dropped so a burst
  cannot build seconds of latency. `tx_repeats × tx_interval` is the repeat
  burst for one command (200 ms at defaults).
- A missing or reset radio is detected once per second and the full profile is
  restored. Reception resumes after every packet, including failed transmissions.
- The nRF24 is half-duplex: packets can be missed while transmitting, during RF
  interference, or while other components block the loop. NO_ACK completion only
  means the local transmission finished.
- HA brightness/temperature are only pushed while the bar is on. After a proxy
  reboot the state is assumed to match ESPHome's restored light state; use
  `resync` or `toggle_internal_state` if the physical bar was changed meanwhile.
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
