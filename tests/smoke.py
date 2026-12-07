import os
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]

SUPPORT = r'''
#pragma once
#include <array>
#include <cstdint>
#include <deque>
#include <functional>
#include <initializer_list>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>
#define BIT(n) (1U << (n))
#define ESPHOME_LOG_LEVEL 0
#define ESPHOME_LOG_LEVEL_VERBOSE 5
#define ESP_LOGE(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGD(...) ((void)0)
#define ESP_LOGV(...) ((void)0)
#define ESP_LOGCONFIG(...) ((void)0)
#define LOG_PIN(...) ((void)0)
#define LOG_SPI_DEVICE(...) ((void)0)
#define LOG_BUTTON(...) ((void)0)
namespace hardware {
inline uint64_t us = 0;
inline bool features_locked = false;
inline std::array<uint8_t, 32> reg{};
inline std::array<std::array<uint8_t, 5>, 32> addresses{};
struct RxEntry { uint8_t pipe; uint8_t len; std::array<uint8_t, 17> data; };
inline std::deque<RxEntry> rx;
inline std::vector<std::array<uint8_t, 17>> sent;
inline std::array<uint8_t, 17> payload{};
inline bool ce = false, queued = false, pending = false, first = true;
inline uint8_t command = 0, outcome = 0x20;
inline unsigned offset = 0;
inline uint64_t completion = 0;
inline void update() {
  if (pending && outcome && us >= completion) {
    pending = false;
    reg[7] |= outcome;
    if (outcome == 0x20) { sent.push_back(payload); queued = false; }
  }
}
inline uint8_t status() {
  update();
  return (reg[7] & 0x70) | (rx.empty() ? 0x0E : 0);
}
inline void set_ce(bool value) {
  if (value && !ce && (reg[0] & 3) == 2 && queued
      && addresses[0x10] == std::array<uint8_t, 5>{0x55, 0x55, 0x55, 0x55, 0x55}) {
    pending = true;
    completion = us + 222;
  }
  ce = value;
}
inline bool receiving() {
  return ce && reg[0] == 3 && reg[1] == 0 && (reg[2] & 1) && reg[0x11] == 12
         && (reg[6] & 0x28) == 8
         && addresses[0x0A] == std::array<uint8_t, 5>{0x1C, 0xDD, 0x14, 0x39, 0x53};
}
inline bool receive(const std::array<uint8_t, 12> &frame) {
  if (!receiving() || rx.size() == 3) return false;
  RxEntry entry{0, 12, {}};
  for (unsigned i = 0; i < 12; ++i) entry.data[i] = frame[i];
  rx.push_back(entry);
  reg[7] |= 0x40;
  return true;
}
inline uint8_t transfer(uint8_t value) {
  us += 2;
  update();
  if (first) {
    first = false; command = value; offset = 0;
    if (command == 0xE1) { queued = false; pending = false; }
    if (command == 0xE2) rx.clear();
    return status();
  }
  unsigned index = offset++;
  if (command < 0x20) {
    if (command == 7) return status();
    if (command == 0x17) return (queued ? 0 : 0x10) | (rx.empty() ? 1 : 0);
    return reg[command];
  }
  if (command < 0x40) {
    if (index < 5) addresses[command & 31][index] = value;
    if (index == 0) {
      if ((command & 31) == 7) reg[7] &= ~(value & 0x70);
      else if ((command & 31) == 6) reg[6] = value & 0xFE;  // genuine nRF24L01+: bit 0 reads 0
      else if ((command & 31) != 0x1D || !features_locked) reg[command & 31] = value;
    }
  } else if (command == 0x50 && value == 0x73) {
    features_locked = !features_locked;
  } else if (command == 0x61 && !rx.empty()) {
    return index < rx.front().len ? rx.front().data.at(index) : 0;
  } else if ((command == 0xA0 || command == 0xB0) && index < payload.size()) {
    payload[index] = value;
  }
  return status();
}
inline void end() {
  if (command == 0x61 && !rx.empty()) rx.pop_front();
  if (command == 0xA0 || (command == 0xB0 && (reg[0x1D] & 1))) queued = true;
}
inline void reset() {
  us = 0; reg.fill(0); reg[0] = 0x0C; reg[3] = 3;
  rx.clear(); sent.clear(); payload.fill(0); addresses = {};
  ce = queued = pending = false; first = true; outcome = 0x20;
  features_locked = false;
}
}
inline void esp_rom_delay_us(uint32_t us) { hardware::us += us; hardware::update(); }
namespace esphome {
inline uint32_t millis() { return uint32_t(hardware::us / 1000); }
inline uint32_t micros() { return uint32_t(hardware::us); }
inline void delay(uint32_t ms) { esp_rom_delay_us(ms * 1000); }
inline void delayMicroseconds(uint32_t us) { esp_rom_delay_us(us); }
inline void yield() { esp_rom_delay_us(100); }
template<class T> using optional = std::optional<T>;
namespace setup_priority { inline constexpr float DATA = 600; }
class Component {
 public:
  virtual ~Component() = default;
  virtual void setup() {}
  virtual void loop() {}
  virtual void dump_config() {}
  virtual float get_setup_priority() const { return 0; }
  void mark_failed() {}
};
class HighFrequencyLoopRequester {
 public:
  void start() { active = true; }
  void stop() { active = false; }
  inline static bool active = false;
};
class GPIOPin {
 public:
  void setup() {}
  void digital_write(bool value) { hardware::set_ce(value); }
};
template<typename T> class Parented {
 public:
  void set_parent(T *parent) { this->parent_ = parent; }
 protected:
  T *parent_{nullptr};
};
namespace spi {
enum { BIT_ORDER_MSB_FIRST, CLOCK_POLARITY_LOW, CLOCK_PHASE_LEADING, DATA_RATE_1MHZ, DATA_RATE_4MHZ };
template<int, int, int, int> class SPIDevice {
 public:
  void spi_setup() {}
  void enable() { hardware::first = true; }
  void disable() { hardware::end(); }
  uint8_t transfer_byte(uint8_t value) { return hardware::transfer(value); }
  void read_array(uint8_t *data, unsigned len) { for (unsigned i=0; i<len; ++i) data[i]=transfer_byte(0xFF); }
  void write_array(const uint8_t *data, unsigned len) { for (unsigned i=0; i<len; ++i) transfer_byte(data[i]); }
};
}
template<typename... Ts>
class Trigger {
 public:
  std::vector<std::tuple<Ts...>> calls;
  void trigger(Ts... values) { calls.emplace_back(values...); }
};
namespace light {
enum class ColorMode { ON_OFF, BRIGHTNESS, COLOR_TEMPERATURE };
class LightTraits {
 public:
  void set_supported_color_modes(std::initializer_list<ColorMode>) {}
  float min_mireds{0}, max_mireds{0};
  void set_min_mireds(float value) { min_mireds = value; }
  void set_max_mireds(float value) { max_mireds = value; }
};
struct LightColorValues {
  ColorMode color_mode{ColorMode::COLOR_TEMPERATURE};
  bool on{false};
  float brightness{0};
  float color_temperature{0};
  bool is_on() const { return on; }
  float get_brightness() const { return brightness; }
  float get_color_temperature() const { return color_temperature; }
  void set_color_mode(ColorMode mode) { color_mode = mode; }
  void set_state(bool value) { on = value; }
  void set_brightness(float value) { brightness = value; }
  void set_color_temperature(float value) { color_temperature = value; }
};
class LightState;
class LightOutput {
 public:
  virtual ~LightOutput() = default;
  virtual LightTraits get_traits() = 0;
  virtual void setup_state(LightState *state) = 0;
  virtual void write_state(LightState *state) = 0;
};
class LightState {
 public:
  LightColorValues current_values;
  LightColorValues remote_values;
  LightOutput *output{nullptr};
  bool next_write{false};
  bool set_external_state(const LightColorValues &values) {
    if (next_write) return false;
    current_values = values;
    remote_values = values;
    return true;
  }
  void loop() {
    if (next_write && output != nullptr) {
      next_write = false;
      output->write_state(this);
    }
  }
};
}
namespace event {
class Event {
 public:
  virtual ~Event() = default;
  void trigger(const std::string &action) { last_action = action; }
  const std::string &get_name() const { return name; }
  std::string name;
  std::string last_action;
};
}
namespace button {
class Button {
 public:
  virtual ~Button() = default;
  virtual void press_action() = 0;
};
}
}
'''

CHECK = r'''
#include "esphome/components/xiaomi_lightbar/xiaomi_lightbar.h"
#include "esphome/components/xiaomi_lightbar/lightbar_light.h"
#include "esphome/components/xiaomi_lightbar/lightbar_event.h"
#include "esphome/components/xiaomi_lightbar/lightbar_button.h"
#include "esphome/components/xiaomi_lightbar/crc16.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
using namespace esphome;
using namespace esphome::xiaomi_lightbar;

static int failures = 0;
void check(bool ok, const char *name) {
  std::printf("%s: %s\n", ok ? "PASS" : "FAIL", name);
  if (!ok) ++failures;
}

std::array<uint8_t, 17> plain_frame(uint8_t sequence, uint8_t command, uint8_t options = 1) {
  std::array<uint8_t, 17> data{0x53, 0x39, 0x14, 0xDD, 0x1C, 0x49, 0x34, 0x12,
                              0x22, 0x44, 0x11, 0xFF, sequence, command, options};
  auto crc = crc16_lightbar(data.data(), 15);
  data[15] = crc >> 8; data[16] = crc;
  return data;
}

std::array<uint8_t, 12> frame(uint8_t sequence, uint8_t command, uint8_t options = 1) {
  auto data = plain_frame(sequence, command, options);
  std::array<uint8_t, 12> raw{};
  for (unsigned i = 0; i < 12; ++i) raw[i] = data[i + 5];
  return raw;
}

struct Remote : XiaomiLightbarRemoteBase {
  std::vector<std::pair<uint8_t, uint8_t>> commands;
  void on_command(uint8_t command, uint8_t options) override { commands.emplace_back(command, options); }
};

struct FakeLight : XiaomiLightbarLightBase {
  int resync{0}, toggles{0};
  std::vector<std::pair<uint8_t, uint8_t>> commands;
  void on_remote_command(uint8_t command, uint8_t options) override { commands.emplace_back(command, options); }
  void request_resync() override { ++resync; }
  void toggle_internal_state() override { ++toggles; }
};

struct TestButton : XiaomiLightbarButton {
  void press() { press_action(); }
};

struct Hub : XiaomiLightbarHub { using XiaomiLightbarHub::transmit_; };

static void run(Hub &hub, unsigned rounds = 12) {
  for (unsigned i = 0; i < rounds; ++i) { delay(10); hub.loop(); }
}

int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  // --- radio profile, RX, CRC, dedup, forwarding ---
  hardware::reset();
  hardware::features_locked = true;
  hardware::reg[7] = 0x70;
  GPIOPin pin;
  Hub hub;
  Remote remote;
  FakeLight target;
  remote.set_serial(0x224411); remote.set_forward_to(0xAF430C);
  target.set_serial(0xAF430C);
  hub.set_ce_pin(&pin); hub.set_tx_repeats(20); hub.set_tx_interval(10); hub.register_remote(&remote); hub.register_light(&target); hub.setup();
  check(hardware::receiving() && (hardware::reg[7] & 0x70) == 0
        && !hardware::features_locked && HighFrequencyLoopRequester::active,
        "boot unlocks NO_ACK, enters RX and tolerates RF_SETUP bit 0 reading 0");
  check((hardware::reg[6] & 1) == 0, "genuine nRF24L01+ RF_SETUP bit 0 is ignored by the profile check");

  hardware::receive(frame(1, 1)); hardware::receive(frame(2, 4)); hardware::receive(frame(3, 5));
  hub.loop();
  check(remote.commands == std::vector<std::pair<uint8_t,uint8_t>>({{1,1},{4,1},{5,1}}) && hardware::rx.empty(),
        "one loop delivers three queued commands");
  check(target.commands == std::vector<std::pair<uint8_t,uint8_t>>({{1,1},{4,1},{5,1}}),
        "forwarded commands update the local light state");
  check(hardware::sent.size() == 1 && hardware::receiving(), "RX resumes after the first TX repeat");

  auto corrupt = frame(4, 2); corrupt[8] ^= 0x20;
  auto foreign = frame(4, 2); foreign[0] ^= 0x20;
  hardware::receive(frame(3, 5)); hardware::receive(corrupt); hardware::receive(foreign);
  hub.loop();
  check(remote.commands.size() == 3, "duplicates, bad CRC and wrong preamble are ignored");

  hardware::receive(frame(4, 2, 7));
  hub.loop();
  check(remote.commands.size() == 4 && remote.commands.back() == std::make_pair(uint8_t(2), uint8_t(7)),
        "new remote action arrives while the previous TX burst is pending");
  run(hub, 80);
  bool valid = hardware::sent.size() == 48;
  const uint8_t commands[] = {1,4,5,2};
  for (unsigned i=0; i<hardware::sent.size() && valid; ++i) {
    const auto &data = hardware::sent[i];
    auto crc = crc16_lightbar(data.data(), 15);
    const unsigned group = i < 20 ? 0 : i < 24 ? 1 : i < 28 ? 2 : 3;
    valid &= data[8] == 0xAF && data[9] == 0x43 && data[10] == 0x0C
             && data[12] == group + 1 && data[13] == commands[group]
             && data[15] == (crc >> 8) && data[16] == (crc & 255);
  }
  check(valid && hardware::receiving(), "forwarded toggle retains its full burst while queued steps still preempt");

  const auto payload = hardware::sent.front();
  hardware::receive(frame(5, 6));
  hardware::reg[7] |= 0x30;
  auto started = hardware::us;
  auto previous = hardware::sent.size();
  check(hub.transmit_(payload.data()) && hardware::sent.size() == previous+1 && hardware::us-started < 500,
        "stale TX flags and unread RX cannot cause premature TX completion");
  check(hardware::receiving() && hardware::rx.size() == 1 && (hardware::status() & 0x40),
        "TX preserves pending RX payload");
  hardware::outcome = 0x10;
  check(!hub.transmit_(payload.data()) && !hardware::queued && hardware::receiving() && hardware::rx.size() == 1 && (hardware::status() & 0x40),
        "MAX_RT discards unsent TX and resumes RX without flushing it");
  hardware::outcome = 0;
  hardware::us = UINT32_MAX - 2000;
  started = hardware::us;
  check(!hub.transmit_(payload.data()) && hardware::us-started >= 5000 && hardware::us-started < 5300
        && !hardware::queued && hardware::receiving() && hardware::rx.size() == 1 && (hardware::status() & 0x40),
        "missing TX status restores RX after 5 ms across micros rollover");
  hardware::outcome = 0x20;
  hub.loop();
  check(remote.commands.back() == std::make_pair(uint8_t(6), uint8_t(1)),
        "pending RESET is delivered after failed TX");
  run(hub, 120);

  hub.set_tx_repeats(1);
  previous = hardware::sent.size();
  for (unsigned i=0; i<256; ++i) {
    hub.send_command(0x010203, COMMAND_RESET, 0);
    delay(10); hub.loop();
    delay(10); hub.loop();
  }
  valid = hardware::sent.size() == previous+256;
  for (unsigned i=0; i<256; ++i) {
    const auto &data = hardware::sent.at(previous+i);
    auto crc = crc16_lightbar(data.data(), 15);
    valid &= data[8] == 1 && data[9] == 2 && data[10] == 3 && data[12] == uint8_t(i+1)
             && data[13] == COMMAND_RESET && data[14] == 0 && data[15] == (crc >> 8) && data[16] == (crc & 255);
  }
  check(valid, "per-target sequence wraps from 255 to 0 with valid CRC");
  hardware::receive(frame(255, 3)); hub.loop();
  hardware::receive(frame(0, 4)); hub.loop();
  hardware::receive(frame(0, 4)); hub.loop();
  check(remote.commands.size() == 7, "RX sequence rollover does not discard a new action");

  hardware::reg[3] = 0xFF;
  delay(1001); hub.loop();
  check(!hardware::ce && !HighFrequencyLoopRequester::active, "unavailable radio releases high-frequency polling");
  auto clock = hardware::us;
  hardware::reset(); hardware::us = clock;
  delay(1001); hub.loop();
  check(hardware::receiving() && HighFrequencyLoopRequester::active, "radio recovery reapplies the complete profile");

  // --- TX queue is bounded ---
  hardware::reset(); hardware::sent.clear();
  Hub queue_hub;
  queue_hub.set_ce_pin(&pin); queue_hub.set_tx_repeats(1); queue_hub.setup();
  Remote busy_remote;
  FakeLight busy_light;
  busy_remote.set_serial(0x224411); busy_remote.set_forward_to(0xAF430C);
  busy_light.set_serial(0xAF430C);
  queue_hub.register_remote(&busy_remote); queue_hub.register_light(&busy_light);
  for (unsigned i=0; i<Hub::TX_QUEUE_SIZE; ++i)
    queue_hub.send_command(0x010203, COMMAND_RESET, uint8_t(i+1));
  hardware::receive(frame(1, COMMAND_ON_OFF));
  run(queue_hub, 12);
  valid = hardware::sent.size() == Hub::TX_QUEUE_SIZE;
  for (unsigned i=0; valid && i<Hub::TX_QUEUE_SIZE; ++i)
    valid = hardware::sent[i][14] == i+1 && hardware::sent[i][10] == 3;
  check(valid && busy_remote.commands.size() == 1 && busy_light.commands.empty(),
        "full queue preserves every accepted command and reports the RX event without applying its rejected forward");

  hardware::sent.clear();
  queue_hub.set_tx_repeats(6);
  queue_hub.send_command(0x010203, COMMAND_BRIGHTER, 1);
  queue_hub.send_command(0x010203, COMMAND_RESET);
  hardware::outcome = 0x10;
  run(queue_hub, 4);
  hardware::outcome = 0x20;
  run(queue_hub, 12);
  valid = hardware::sent.size() == 10;
  for (unsigned i=0; valid && i<10; ++i)
    valid = hardware::sent[i][13] == (i < 4 ? COMMAND_BRIGHTER : COMMAND_RESET);
  check(valid, "four failed attempts cannot preempt the first command before four completed copies");

  hardware::sent.clear();
  queue_hub.send_command(0x010203, COMMAND_ON_OFF);
  queue_hub.send_command(0x010203, COMMAND_RESET);
  hardware::outcome = 0x10;
  run(queue_hub, 6);
  hardware::outcome = 0x20;
  run(queue_hub, 8);
  check(hardware::sent.size() == 6 && hardware::sent.front()[13] == COMMAND_RESET,
        "persistent TX failure cannot wedge the next command");

  // --- unstarted step merging ---
  hardware::reset(); hardware::sent.clear();
  Hub merge_hub;
  merge_hub.set_ce_pin(&pin); merge_hub.set_tx_repeats(1); merge_hub.setup();
  merge_hub.send_command(0x010203, COMMAND_RESET, 0);
  merge_hub.send_command(0x010203, COMMAND_DIMMER, 0xFE); // -2
  merge_hub.send_command(0x010203, COMMAND_DIMMER, 0xFD); // -3 -> merges to -5 (0xFB)
  run(merge_hub, 8);
  check(hardware::sent.size() == 2 && hardware::sent[1][12] == 2
        && hardware::sent[1][13] == COMMAND_DIMMER && hardware::sent[1][14] == 0xFB,
        "consecutive unstarted relative steps merge into a single burst");
  // --- light absolute state, remote sync, resync ---
  hardware::reset(); hardware::sent.clear();
  Hub light_hub;
  light::LightState state;
  XiaomiLightbarLight light;
  light_hub.set_ce_pin(&pin); light_hub.set_tx_repeats(1); light_hub.setup();
  light.set_parent(&light_hub); light.set_serial(0xAF430C);
  state.output = &light; light.setup_state(&state);
  light_hub.register_light(&light);
  light_hub.loop();
  check(light.get_traits().min_mireds == 153.0f, "traits are available");

  state.current_values.on = false;
  light.write_state(&state);
  run(light_hub, 4);
  check(hardware::sent.empty(), "initial restored OFF syncs assumed state without toggling the lamp");

  state.current_values.on = true;
  state.current_values.brightness = 8.0f / 15.0f;
  state.current_values.color_temperature = 153.0f;
  for (unsigned i=0; i<Hub::TX_QUEUE_SIZE-4; ++i)
    light_hub.send_command(0x010203, COMMAND_RESET);
  light.write_state(&state);
  run(light_hub, 12);
  check(hardware::sent.size() == Hub::TX_QUEUE_SIZE-4 && !state.current_values.on,
        "an ON write requiring five slots emits no partial toggle or calibration when only four fit");
  hardware::sent.clear();
  state.current_values.on = true;
  light.write_state(&state);
  light_hub.loop();
  bool sequence = hardware::sent.size() == 1 && hardware::sent.front()[13] == COMMAND_ON_OFF;
  for (unsigned copy=1; copy<20; ++copy) {
    delay(5); light_hub.loop();
    sequence &= hardware::sent.size() == copy && hardware::receiving();
    delay(5); light_hub.loop();
    sequence &= hardware::sent.size() == copy+1 && hardware::sent.back() == hardware::sent.front();
  }
  run(light_hub, 12);
  sequence &= hardware::sent.size() == 24;
  if (sequence) {
    sequence = hardware::sent[20][13] == 0x05 && hardware::sent[20][14] == 0xF0
            && hardware::sent[21][13] == 0x04 && hardware::sent[21][14] == 0x08
            && hardware::sent[22][13] == 0x02 && hardware::sent[22][14] == 0xF0
            && hardware::sent[23][13] == 0x03 && hardware::sent[23][14] == 0x0F;
  }
  check(sequence, "HA power sends 20 identical spaced copies before calibration with RX active between copies");

  previous = hardware::sent.size();
  light.on_remote_command(COMMAND_BRIGHTER, 3);
  state.loop();
  run(light_hub, 12);
  check(hardware::sent.size() == previous && !state.next_write
        && state.current_values.brightness > 10.9f / 15.0f && state.current_values.brightness < 11.1f / 15.0f,
        "forwarded rotation publishes the updated brightness without scheduling a write");
  light.on_remote_command(COMMAND_DIMMER, 0xFE);  // -2 in two's complement -> 11 - 2 == 9
  state.loop();
  check(state.current_values.brightness > 8.9f / 15.0f && state.current_values.brightness < 9.1f / 15.0f,
        "negative two's-complement remote steps decode to the right magnitude");
  light.on_remote_command(COMMAND_ON_OFF, 0);
  state.loop();
  run(light_hub, 12);
  check(hardware::sent.size() == previous && !state.current_values.on,
        "forwarded on/off updates the HA state without echoing RF");
  light.on_remote_command(COMMAND_ON_OFF, 0);
  state.loop();
  check(state.current_values.on, "a second forwarded on/off turns the state back on");

  previous = hardware::sent.size();
  state.current_values.brightness = 12.0f / 15.0f;
  light.write_state(&state);
  run(light_hub, 6);
  check(hardware::sent.size() == previous + 1
        && hardware::sent.back()[13] == COMMAND_BRIGHTER && hardware::sent.back()[14] == 3,
        "calibrated mid-range brightness change sends a single relative step");

  for (unsigned i=0; i<Hub::TX_QUEUE_SIZE-3; ++i)
    light_hub.send_command(0x010203, COMMAND_RESET);
  light.request_resync();
  run(light_hub, 12);
  previous = hardware::sent.size();
  state.current_values.brightness = 11.0f / 15.0f;
  light.write_state(&state);
  run(light_hub, 12);
  check(hardware::sent.size() == previous + 1 && hardware::sent.back()[13] == COMMAND_DIMMER
        && hardware::sent.back()[14] == 0xFF, "rejected resync preserves calibration for the next relative write");

  previous = hardware::sent.size();
  light.request_resync();
  run(light_hub, 12);
  check(hardware::sent.size() == previous + 4
        && hardware::sent[previous][13] == 0x05 && hardware::sent[previous][14] == 0xF0
        && hardware::sent[previous+1][13] == 0x04 && hardware::sent[previous+1][14] == 11
        && hardware::sent[previous+2][13] == 0x02 && hardware::sent[previous+2][14] == 0xF0
        && hardware::sent[previous+3][13] == 0x03 && hardware::sent[previous+3][14] == 15,
        "resync re-sends the absolute state when the light is on");

  state.current_values.on = true;
  state.current_values.color_temperature = 370.0f;
  light.write_state(&state);
  run(light_hub, 12);
  check(hardware::sent.back()[13] == 0x03 && hardware::sent.back()[14] == 0x00,
        "warmest mireds maps to step 0");

  // --- event triggers fan out and pass the positive step magnitude ---
  XiaomiLightbarEvent event;
  XiaomiLightbarActionTrigger first, second, ccw;
  event.set_serial(0x224411);
  event.add_action_trigger("turn_clockwise", &first);
  event.add_action_trigger("turn_clockwise", &second);
  event.add_action_trigger("turn_counterclockwise", &ccw);
  event.on_command(COMMAND_BRIGHTER, 5);
  event.on_command(COMMAND_DIMMER, 0xFE);
  check(event.last_action == "turn_counterclockwise" && first.calls.size() == 1 && second.calls.size() == 1
        && std::get<0>(first.calls[0]) == 5 && ccw.calls.size() == 1 && std::get<0>(ccw.calls[0]) == 2,
        "multiple triggers fire and convert two's-complement steps to positive magnitudes");

  // --- buttons ---
  hardware::reset(); hardware::sent.clear();
  Hub button_hub;
  FakeLight fake;
  button_hub.set_ce_pin(&pin); button_hub.set_tx_repeats(1); button_hub.setup();
  fake.set_serial(0xAF430C);
  button_hub.register_light(&fake);
  TestButton pair, resync, toggle;
  for (auto *b : {&pair, &resync, &toggle}) {
    b->set_parent(&button_hub);
    b->set_serial(0xAF430C);
  }
  pair.set_button_type(BUTTON_TYPE_PAIR);
  resync.set_button_type(BUTTON_TYPE_RESYNC);
  toggle.set_button_type(BUTTON_TYPE_TOGGLE_INTERNAL_STATE);
  pair.press();
  run(button_hub, 6);
  check(hardware::sent.size() == 1 && hardware::sent[0][13] == 0x06, "pair sends RESET");
  resync.press();
  toggle.press();
  check(fake.resync == 1 && fake.toggles == 1, "resync and toggle reach the registered light");

  std::printf("%d failure(s)\n", failures);
  return failures == 0 ? 0 : 1;
}
'''

with tempfile.TemporaryDirectory(prefix="lightbar-smoke-") as directory:
    temporary = Path(directory)
    (temporary / "support.h").write_text(SUPPORT)
    for header in (
        "core/component.h", "core/gpio.h", "core/helpers.h", "core/hal.h",
        "core/log.h", "core/optional.h", "core/automation.h",
        "components/spi/spi.h", "components/light/light_output.h",
        "components/light/light_state.h", "components/light/light_traits.h",
        "components/event/event.h", "components/button/button.h",
    ):
        target = temporary / "esphome" / header
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text('#include "support.h"\n')
    (temporary / "esphome/components/xiaomi_lightbar").symlink_to(
        ROOT / "components/xiaomi_lightbar"
    )
    source = temporary / "smoke.cpp"
    source.write_text(CHECK)
    executable = temporary / "smoke"
    component = ROOT / "components/xiaomi_lightbar"
    subprocess.run(
        [
            os.environ.get("CXX", "c++"), "-std=c++17", "-O1", "-g",
            "-fsanitize=address,undefined", "-I", str(temporary), str(source),
            str(component / "nrf24.cpp"), str(component / "xiaomi_lightbar.cpp"),
            str(component / "lightbar_light.cpp"), str(component / "lightbar_event.cpp"),
            str(component / "lightbar_button.cpp"), "-o", str(executable),
        ],
        check=True,
    )
    subprocess.run([str(executable)], check=True, timeout=30)
