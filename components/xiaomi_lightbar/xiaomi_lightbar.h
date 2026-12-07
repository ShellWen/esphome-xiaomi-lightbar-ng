#pragma once

#include <cstdint>
#include <map>
#include <vector>

#include "esphome/core/component.h"
#include "esphome/core/gpio.h"
#include "esphome/core/helpers.h"
#include "esphome/core/optional.h"
#include "esphome/components/spi/spi.h"
#include "nrf24.h"

namespace esphome {
namespace xiaomi_lightbar {

// First byte of the two-byte command id. The second byte is a signed step.
enum Command : uint8_t {
  COMMAND_ON_OFF = 0x01,
  COMMAND_COOLER = 0x02,
  COMMAND_WARMER = 0x03,
  COMMAND_BRIGHTER = 0x04,
  COMMAND_DIMMER = 0x05,
  COMMAND_RESET = 0x06,
};

// A step outside 1..15 saturates the axis and latches it; the next command in
// the opposite direction applies the latched value. Together with a following
// absolute step this sets an absolute value without visible intermediate states.
static const uint8_t OPTION_SATURATE = 0xF0;


class XiaomiLightbarRemoteBase {
 public:
  virtual ~XiaomiLightbarRemoteBase() = default;
  void set_serial(uint32_t serial) { this->remote_serial_ = serial; }
  uint32_t get_serial() const { return this->remote_serial_; }
  void set_forward_to(uint32_t serial) { this->forward_to_ = serial; }
  optional<uint32_t> get_forward_to() const { return this->forward_to_; }
  virtual void on_command(uint8_t command, uint8_t options) = 0;

 protected:
  uint32_t remote_serial_{0};
  optional<uint32_t> forward_to_;
};

class XiaomiLightbarLightBase {
 public:
  virtual ~XiaomiLightbarLightBase() = default;
  void set_serial(uint32_t serial) { this->light_serial_ = serial; }
  uint32_t get_serial() const { return this->light_serial_; }
  // Apply a command that was already forwarded to this light's serial.
  virtual void on_remote_command(uint8_t command, uint8_t options) = 0;
  // Forget the cached absolute state and re-send it from the current HA values.
  virtual void request_resync() = 0;
  // Flip the optimistic on/off state without transmitting anything.
  virtual void toggle_internal_state() = 0;

 protected:
  uint32_t light_serial_{0};
};

class XiaomiLightbarHub : public Component,
                         public spi::SPIDevice<spi::BIT_ORDER_MSB_FIRST, spi::CLOCK_POLARITY_LOW,
                                               spi::CLOCK_PHASE_LEADING, spi::DATA_RATE_4MHZ> {
 public:
  static constexpr uint8_t PAYLOAD_SIZE = 17;
  static constexpr uint8_t RX_PAYLOAD_SIZE = 12;
  static constexpr uint8_t TX_QUEUE_SIZE = 8;
  static constexpr uint8_t RX_STATE_SIZE = 16;
  static constexpr uint32_t TX_TIMEOUT_MS = 95;
  static constexpr uint32_t RADIO_CHECK_INTERVAL_MS = 1000;

  void setup() override;
  void loop() override;
  void dump_config() override;
  float get_setup_priority() const override { return setup_priority::DATA; }

  void set_ce_pin(GPIOPin *pin) { this->ce_pin_ = pin; }
  void set_pa_level(nRF24L01::rf24_pa_dbm_e level) { this->pa_level_ = level; }
  void set_channel(uint8_t channel) { this->channel_ = channel; }
  void set_tx_repeats(uint8_t repeats) { this->tx_repeats_ = repeats; }
  void set_tx_interval(uint32_t interval_ms) { this->tx_interval_ = interval_ms; }
  void set_high_frequency_polling(bool enabled) { this->high_frequency_polling_ = enabled; }

  void send_command(uint32_t serial, uint8_t command, uint8_t options = 0x00);

  void register_remote(XiaomiLightbarRemoteBase *remote) { this->remotes_.push_back(remote); }
  void register_light(XiaomiLightbarLightBase *light) { this->lights_.push_back(light); }
  XiaomiLightbarLightBase *get_light(uint32_t serial);

 protected:
  struct TxJob {
    uint8_t frame[PAYLOAD_SIZE];
    uint32_t serial;
    uint8_t repeats_left;
    bool started;
  };
  struct RxState {
    uint32_t serial;
    uint8_t last_seq;
    bool seen;
  };

  uint8_t read_register_(uint8_t reg);
  void write_register_(uint8_t reg, uint8_t value);
  void write_register_(uint8_t reg, const uint8_t *data, uint8_t len);
  void radio_command_(uint8_t command);
  bool configure_radio_();
  bool radio_profile_ok_();
  bool read_packet_(uint8_t *packet);
  bool transmit_(const uint8_t *packet);
  uint8_t next_sequence_(uint32_t serial);
  RxState &rx_state_for_(uint32_t serial);
  void build_frame_(uint8_t *frame, uint32_t serial, uint8_t seq, uint8_t command, uint8_t options);
  bool try_merge_step_(uint32_t serial, uint8_t command, uint8_t options);
  void enqueue_(uint32_t serial, const uint8_t *frame);
  void on_radio_data_(const uint8_t *raw, uint8_t len);
  void handle_packet_(const uint8_t *data);

  GPIOPin *ce_pin_{nullptr};
  nRF24L01::rf24_pa_dbm_e pa_level_{nRF24L01::RF24_PA_MAX};
  HighFrequencyLoopRequester high_frequency_loop_;
  uint8_t channel_{68};
  uint8_t tx_repeats_{12};
  uint32_t tx_interval_{5};

  TxJob tx_queue_[TX_QUEUE_SIZE];
  uint8_t tx_head_{0};
  uint8_t tx_tail_{0};
  uint8_t tx_count_{0};
  uint32_t last_tx_ms_{0};

  bool radio_ready_{false};
  bool high_frequency_polling_{true};
  uint32_t last_profile_check_ms_{0};
  uint32_t last_stats_ms_{0};
  uint32_t rx_raw_count_{0};
  uint32_t rx_full_count_{0};
  uint32_t rx_foreign_count_{0};
  uint32_t rx_crc_fail_count_{0};
  uint32_t rx_dup_count_{0};
  uint32_t rx_ok_count_{0};
  std::map<uint32_t, uint8_t> tx_sequence_;
  RxState rx_state_[RX_STATE_SIZE];
  uint8_t rx_state_count_{0};

  std::vector<XiaomiLightbarRemoteBase *> remotes_;
  std::vector<XiaomiLightbarLightBase *> lights_;
};

}  // namespace xiaomi_lightbar
}  // namespace esphome
