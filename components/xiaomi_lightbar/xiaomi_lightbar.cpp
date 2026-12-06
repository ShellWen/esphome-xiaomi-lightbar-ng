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
  uint8_t packet[PAYLOAD_SIZE];
  for (uint8_t packets = 0; packets < 3 && this->read_packet_(packet); ++packets)
    this->on_radio_data_(packet, sizeof(packet));

  const uint32_t tx_now = millis();
  if (this->tx_count_ > 0 && tx_now - this->last_tx_ms_ >= this->tx_interval_) {
    TxJob &job = this->tx_queue_[this->tx_head_];
    if (!this->transmit_(job.frame))
      ESP_LOGW(TAG, "Radio transmission failed");
    this->last_tx_ms_ = tx_now;
    if (--job.repeats_left == 0) {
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

void XiaomiLightbarHub::enqueue_(const uint8_t *frame) {
  if (this->tx_count_ == TX_QUEUE_SIZE) {
    // Drop the oldest job so a stuck queue cannot build seconds of latency.
    this->tx_head_ = (this->tx_head_ + 1) % TX_QUEUE_SIZE;
    --this->tx_count_;
    ESP_LOGW(TAG, "TX queue full, dropping oldest command");
  }
  TxJob &job = this->tx_queue_[this->tx_tail_];
  memcpy(job.frame, frame, PAYLOAD_SIZE);
  job.repeats_left = this->tx_repeats_;
  this->tx_tail_ = (this->tx_tail_ + 1) % TX_QUEUE_SIZE;
  ++this->tx_count_;
}

void XiaomiLightbarHub::send_command(uint32_t serial, uint8_t command, uint8_t options) {
  uint8_t frame[PAYLOAD_SIZE];
  memcpy(frame, PREAMBLE, sizeof(PREAMBLE));
  frame[8] = (serial >> 16) & 0xFF;
  frame[9] = (serial >> 8) & 0xFF;
  frame[10] = serial & 0xFF;
  frame[11] = 0xFF;
  frame[12] = this->next_sequence_(serial);
  frame[13] = command;
  frame[14] = options;
  uint16_t crc = crc16_lightbar(frame, 15);
  frame[15] = (crc >> 8) & 0xFF;
  frame[16] = crc & 0xFF;
  if (this->tx_count_ == 0)
    this->last_tx_ms_ = millis() - this->tx_interval_;
  this->enqueue_(frame);
  ESP_LOGD(TAG, "Queued command 0x%02X (options 0x%02X) for serial 0x%06X", command, options,
           (unsigned) serial);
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
  if (len < PAYLOAD_SIZE)
    return;
  uint8_t data[PAYLOAD_SIZE];
  data[0] = 0x50 | (raw[0] >> 5);
  for (uint8_t i = 1; i < PAYLOAD_SIZE; i++) {
    data[i] = static_cast<uint8_t>(((raw[i - 1] >> 1) & 0x0F) << 4) |
              static_cast<uint8_t>((raw[i - 1] & 0x01) << 3) | static_cast<uint8_t>(raw[i] >> 5);
  }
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
      auto forward_to = remote->get_forward_to();
      if (forward_to.has_value()) {
        this->send_command(*forward_to, command, options);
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
