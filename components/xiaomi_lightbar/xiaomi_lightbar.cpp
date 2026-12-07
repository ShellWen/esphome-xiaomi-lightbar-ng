#include "xiaomi_lightbar.h"
#include "crc16.h"

#include <cstring>

#include "esphome/core/hal.h"
#include "esphome/core/log.h"

namespace esphome {
namespace xiaomi_lightbar {

static const char *const TAG = "xiaomi_lightbar";

static const uint8_t PREAMBLE[8] = {0x53, 0x39, 0x14, 0xDD, 0x1C, 0x49, 0x34, 0x12};

void XiaomiLightbarHub::setup() {
  this->ce_pin_->setup();
  this->ce_pin_->digital_write(false);
  this->spi_setup();
  delay(10);
  this->radio_ready_ = this->configure_radio_();
  this->last_profile_check_ms_ = millis();
  this->last_stats_ms_ = this->last_profile_check_ms_;
  if (this->radio_ready_ && this->high_frequency_polling_)
    this->high_frequency_loop_.start();
  else if (!this->radio_ready_)
    ESP_LOGE(TAG, "nRF24 radio not responding; retrying in loop");
}


void XiaomiLightbarHub::loop() {
  const uint32_t now = millis();

  if (now - this->last_profile_check_ms_ >= RADIO_CHECK_INTERVAL_MS) {
    this->last_profile_check_ms_ = now;
    if (!this->radio_ready_ || !this->radio_profile_ok_()) {
      ESP_LOGW(TAG, "Restoring lightbar radio profile");
      this->radio_ready_ = this->configure_radio_();
    }
  }
  if (!this->radio_ready_) {
    this->high_frequency_loop_.stop();
    return;
  }
  if (this->high_frequency_polling_)
    this->high_frequency_loop_.start();
  else
    this->high_frequency_loop_.stop();
  uint8_t packet[RX_PAYLOAD_SIZE];
  for (uint8_t packets = 0; packets < 6 && this->read_packet_(packet); ++packets)
    this->on_radio_data_(packet, sizeof(packet));

  const uint32_t tx_now = millis();
  if (this->tx_count_ > 0 && tx_now - this->last_tx_ms_ >= this->tx_interval_) {
    TxJob &job = this->tx_queue_[this->tx_head_];
    const bool toggle = job.frame[13] == COMMAND_ON_OFF;
    const uint8_t repeats = toggle && this->tx_repeats_ < 20 ? 20 : this->tx_repeats_;
    if (toggle && (job.sent || job.failed) && tx_now - this->last_tx_ms_ < 10)
      return;
    if (this->transmit_(job.frame)) {
      ++job.sent;
    } else if (++job.failed == 1) {
      ESP_LOGW(TAG, "Local TX failed: serial=0x%06X seq=%u cmd=0x%02X", (unsigned) job.serial, job.frame[12],
               job.frame[13]);
    }
    this->last_tx_ms_ = tx_now;
    if (job.sent == repeats || (!toggle && this->tx_count_ > 1 && job.sent >= 4) || job.failed == this->tx_repeats_) {
      if (job.failed == this->tx_repeats_)
        ESP_LOGW(TAG, "TX failure budget exhausted: serial=0x%06X seq=%u sent=%u failed=%u", (unsigned) job.serial,
                 job.frame[12], job.sent, job.failed);
      ESP_LOGV(TAG, "TX done: serial=0x%06X seq=%u cmd=0x%02X sent=%u failed=%u", (unsigned) job.serial,
               job.frame[12], job.frame[13], job.sent, job.failed);
      this->tx_head_ = (this->tx_head_ + 1) % TX_QUEUE_SIZE;
      --this->tx_count_;
    }
  }

  if (now - this->last_stats_ms_ >= 5000) {
    this->last_stats_ms_ = now;
    if (this->rx_raw_count_ > 0) {
      ESP_LOGD(TAG, "RX 5s: raw=%u full=%u foreign=%u crc_fail=%u dup=%u ok=%u",
               (unsigned) this->rx_raw_count_, (unsigned) this->rx_full_count_,
               (unsigned) this->rx_foreign_count_, (unsigned) this->rx_crc_fail_count_,
               (unsigned) this->rx_dup_count_, (unsigned) this->rx_ok_count_);
      this->rx_raw_count_ = 0;
      this->rx_full_count_ = 0;
      this->rx_foreign_count_ = 0;
      this->rx_crc_fail_count_ = 0;
      this->rx_dup_count_ = 0;
      this->rx_ok_count_ = 0;
    }
  }
}

void XiaomiLightbarHub::dump_config() {
  ESP_LOGCONFIG(TAG, "Xiaomi Lightbar Hub:");
  ESP_LOGCONFIG(TAG, "  Channel: %u", this->channel_);
  ESP_LOGCONFIG(TAG, "  TX repeats: %u", this->tx_repeats_);
  ESP_LOGCONFIG(TAG, "  TX interval: %u ms", this->tx_interval_);
  ESP_LOGCONFIG(TAG, "  Lights: %u, Remotes: %u", (unsigned) this->lights_.size(),
                (unsigned) this->remotes_.size());
  ESP_LOGCONFIG(TAG, "  PA level: %u", static_cast<unsigned>(this->pa_level_));
  ESP_LOGCONFIG(TAG, "  Radio ready: %s", this->radio_ready_ ? "yes" : "no");
  ESP_LOGCONFIG(TAG, "  Registers: CONFIG=0x%02X EN_AA=0x%02X EN_RX=0x%02X AW=0x%02X RETR=0x%02X CH=0x%02X RF=0x%02X ST=0x%02X PW0=0x%02X DYN=0x%02X FEAT=0x%02X",
                this->read_register_(nRF24L01::CONFIG), this->read_register_(nRF24L01::EN_AA),
                this->read_register_(nRF24L01::EN_RXADDR), this->read_register_(nRF24L01::SETUP_AW),
                this->read_register_(nRF24L01::SETUP_RETR), this->read_register_(nRF24L01::RF_CH),
                this->read_register_(nRF24L01::RF_SETUP), this->read_register_(nRF24L01::STATUS),
                this->read_register_(nRF24L01::RX_PW_P0), this->read_register_(nRF24L01::DYNPD),
                this->read_register_(nRF24L01::FEATURE));
  LOG_PIN("  CE pin: ", this->ce_pin_);
  LOG_SPI_DEVICE(this);
}

uint8_t XiaomiLightbarHub::next_sequence_(uint32_t serial) {
  uint8_t &seq = this->tx_sequence_[serial];  // value-initialized to 0 on first use
  seq++;                                       // first command uses 1
  return seq;
}

void XiaomiLightbarHub::build_frame_(uint8_t *frame, uint32_t serial, uint8_t seq, uint8_t command,
                                     uint8_t options) {
  memcpy(frame, PREAMBLE, sizeof(PREAMBLE));
  frame[8] = (serial >> 16) & 0xFF;
  frame[9] = (serial >> 8) & 0xFF;
  frame[10] = serial & 0xFF;
  frame[11] = 0xFF;
  frame[12] = seq;
  frame[13] = command;
  frame[14] = options;
  uint16_t crc = crc16_lightbar(frame, 15);
  frame[15] = (crc >> 8) & 0xFF;
  frame[16] = crc & 0xFF;
}

static bool is_relative_step(uint8_t command, uint8_t options) {
  if (command < COMMAND_COOLER || command > COMMAND_DIMMER || options == OPTION_SATURATE)
    return false;
  const int step = static_cast<int8_t>(options);
  return step >= -15 && step <= 15 && step != 0;
}

bool XiaomiLightbarHub::try_merge_step_(uint32_t serial, uint8_t command, uint8_t options) {
  if (this->tx_count_ == 0 || !is_relative_step(command, options))
    return false;
  const uint8_t last_idx = (this->tx_tail_ + TX_QUEUE_SIZE - 1) % TX_QUEUE_SIZE;
  TxJob &last = this->tx_queue_[last_idx];
  if (last.sent != 0 || last.failed != 0 || last.serial != serial || last.frame[13] != command ||
      !is_relative_step(last.frame[13], last.frame[14])) {
    return false;
  }
  const int a = static_cast<int8_t>(last.frame[14]);
  const int b = static_cast<int8_t>(options);
  if ((a > 0) != (b > 0))
    return false;
  int sum = a + b;
  if (sum > 15)
    sum = 15;
  if (sum < -15)
    sum = -15;
  const uint8_t merged = static_cast<uint8_t>(static_cast<int8_t>(sum));
  this->build_frame_(last.frame, serial, last.frame[12], command, merged);
  return true;
}

bool XiaomiLightbarHub::reserve_tx_slots(uint8_t count) const {
  if (count <= TX_QUEUE_SIZE - this->tx_count_)
    return true;
  ESP_LOGW(TAG, "TX queue busy: rejected %u command(s), %u slots free", count, TX_QUEUE_SIZE - this->tx_count_);
  return false;
}

bool XiaomiLightbarHub::send_command(uint32_t serial, uint8_t command, uint8_t options) {
  if (this->try_merge_step_(serial, command, options)) {
    ESP_LOGD(TAG, "Merged step 0x%02X (options 0x%02X) for serial 0x%06X", command, options,
             (unsigned) serial);
    return true;
  }
  if (!this->reserve_tx_slots(1))
    return false;
  TxJob &job = this->tx_queue_[this->tx_tail_];
  this->build_frame_(job.frame, serial, this->next_sequence_(serial), command, options);
  job.serial = serial;
  job.sent = 0;
  job.failed = 0;
  if (this->tx_count_ == 0)
    this->last_tx_ms_ = millis() - this->tx_interval_;
  this->tx_tail_ = (this->tx_tail_ + 1) % TX_QUEUE_SIZE;
  ++this->tx_count_;
  ESP_LOGD(TAG, "Queued command 0x%02X (options 0x%02X) for serial 0x%06X seq=%u", command, options,
           (unsigned) serial, job.frame[12]);
  return true;
}

XiaomiLightbarLightBase *XiaomiLightbarHub::get_light(uint32_t serial) {
  for (auto *light : this->lights_) {
    if (light->get_serial() == serial)
      return light;
  }
  return nullptr;
}

XiaomiLightbarHub::RxState &XiaomiLightbarHub::rx_state_for_(uint32_t serial) {
  for (uint8_t i = 0; i < this->rx_state_count_; i++) {
    if (this->rx_state_[i].serial == serial)
      return this->rx_state_[i];
  }
  if (this->rx_state_count_ == RX_STATE_SIZE) {
    // Only unknown/foreign serials can fill the table; dropping the history
    // merely allows one duplicate burst through.
    this->rx_state_count_ = 0;
  }
  RxState &state = this->rx_state_[this->rx_state_count_++];
  state.serial = serial;
  state.last_seq = 0;
  state.seen = false;
  return state;
}

void XiaomiLightbarHub::on_radio_data_(const uint8_t *raw, uint8_t len) {
  if (len < RX_PAYLOAD_SIZE)
    return;
  if (raw[0] != PREAMBLE[5] || raw[1] != PREAMBLE[6] || raw[2] != PREAMBLE[7]) {
    this->rx_foreign_count_++;
    return;
  }
  uint8_t data[PAYLOAD_SIZE];
  memcpy(data, PREAMBLE, sizeof(PREAMBLE));
  memcpy(data + 8, raw + 3, 9);
  this->handle_packet_(data);
}

void XiaomiLightbarHub::handle_packet_(const uint8_t *data) {
  if (memcmp(data, PREAMBLE, sizeof(PREAMBLE)) != 0) {
    this->rx_foreign_count_++;
    return;  // not a lightbar frame
  }

  uint16_t calculated = crc16_lightbar(data, 15);
  uint16_t received = (static_cast<uint16_t>(data[15]) << 8) | data[16];
  if (calculated != received) {
    this->rx_crc_fail_count_++;
    return;
  }

  uint32_t serial = (static_cast<uint32_t>(data[8]) << 16) |
                    (static_cast<uint32_t>(data[9]) << 8) | static_cast<uint32_t>(data[10]);
  uint8_t seq = data[12];
  uint8_t command = data[13];
  uint8_t options = data[14];

  // Each action is transmitted ~20x with the same sequence number.
  RxState &state = this->rx_state_for_(serial);
  if (state.seen && state.last_seq == seq) {
    this->rx_dup_count_++;
    return;
  }
  this->rx_ok_count_++;
  state.seen = true;
  state.last_seq = seq;
  for (auto *remote : this->remotes_) {
    if (remote->get_serial() == serial) {
      ESP_LOGV(TAG, "RX action: serial=0x%06X seq=%u cmd=0x%02X options=0x%02X", (unsigned) serial, seq, command,
               options);
      auto forward_to = remote->get_forward_to();
      if (forward_to.has_value() && this->send_command(*forward_to, command, options)) {
        auto *light = this->get_light(*forward_to);
        if (light != nullptr)
          light->on_remote_command(command, options);
      }
      remote->on_command(command, options);
      return;
    }
  }
  ESP_LOGI(TAG,
           "Action from unknown serial 0x%06X (command 0x%02X). Add an 'event' with this serial "
           "to handle it.",
           (unsigned) serial, command);
}

}  // namespace xiaomi_lightbar
}  // namespace esphome
