#include "lightbar_light.h"

#include "esphome/core/log.h"

namespace esphome {
namespace xiaomi_lightbar {

static const char *const TAG = "xiaomi_lightbar.light";

static const float MIN_MIREDS = 153.0f;  // 6500 K
static const float MAX_MIREDS = 370.0f;  // 2700 K
static constexpr uint8_t MAX_STEP = 15;

static uint8_t clamp_step(int value) {
  if (value < 0)
    return 0;
  if (value > MAX_STEP)
    return MAX_STEP;
  return static_cast<uint8_t>(value);
}

// Step 0 is the warmest, 15 the coolest.
static uint8_t mireds_to_step(float mireds) {
  if (mireds < MIN_MIREDS)
    mireds = MIN_MIREDS;
  if (mireds > MAX_MIREDS)
    mireds = MAX_MIREDS;
  return static_cast<uint8_t>((1.0f - (mireds - MIN_MIREDS) / (MAX_MIREDS - MIN_MIREDS)) * MAX_STEP +
                              0.5f);
}

static float step_to_mireds(uint8_t step) {
  return MIN_MIREDS + (MAX_STEP - step) * (MAX_MIREDS - MIN_MIREDS) / MAX_STEP;
}

light::LightTraits XiaomiLightbarLight::get_traits() {
  auto traits = light::LightTraits();
  traits.set_supported_color_modes({light::ColorMode::COLOR_TEMPERATURE});
  traits.set_min_mireds(MIN_MIREDS);
  traits.set_max_mireds(MAX_MIREDS);
  return traits;
}

void XiaomiLightbarLight::write_state(light::LightState *state) { this->apply_state_(state, false); }

void XiaomiLightbarLight::apply_state_(light::LightState *state, bool resync) {
  const bool want_on = state->current_values.is_on();
  if (this->parent_ == nullptr)
    return;
  if (!this->state_initialized_) {
    this->state_initialized_ = true;
    if (!want_on) {
      this->assumed_on_ = false;
      return;
    }
  }
  // A toggle and two absolute axis pairs are the largest possible write.
  struct {
    uint8_t command, options;
  } commands[5];
  uint8_t count = 0;
  if (want_on != this->assumed_on_)
    commands[count++] = {COMMAND_ON_OFF, 0};

  uint8_t brightness_step = this->brightness_step_;
  uint8_t temperature_step = this->temperature_step_;
  if (want_on) {
    brightness_step = static_cast<uint8_t>(state->current_values.get_brightness() * MAX_STEP + 0.5f);
    if (resync || !this->has_brightness_ || brightness_step != this->brightness_step_) {
      if (resync || !this->has_brightness_ || brightness_step == 0 || brightness_step == MAX_STEP) {
        commands[count++] = {COMMAND_DIMMER, OPTION_SATURATE};
        commands[count++] = {COMMAND_BRIGHTER, brightness_step};
      } else {
        const int delta = brightness_step - this->brightness_step_;
        commands[count++] = {delta > 0 ? COMMAND_BRIGHTER : COMMAND_DIMMER, static_cast<uint8_t>(delta)};
      }
    }
    temperature_step = mireds_to_step(state->current_values.get_color_temperature());
    if (resync || !this->has_temperature_ || temperature_step != this->temperature_step_) {
      if (resync || !this->has_temperature_ || temperature_step == 0 || temperature_step == MAX_STEP) {
        commands[count++] = {COMMAND_COOLER, OPTION_SATURATE};
        commands[count++] = {COMMAND_WARMER, temperature_step};
      } else {
        const int delta = temperature_step - this->temperature_step_;
        commands[count++] = {delta > 0 ? COMMAND_COOLER : COMMAND_WARMER, static_cast<uint8_t>(delta)};
      }
    }
  }

  // Single steps can still merge into a full queue. Batches need room for every frame.
  if (count > 1 && !this->parent_->reserve_tx_slots(count)) {
    this->publish_state_();
    return;
  }
  for (uint8_t i = 0; i < count; ++i) {
    if (!this->parent_->send_command(this->light_serial_, commands[i].command, commands[i].options)) {
      this->publish_state_();
      return;
    }
  }
  this->assumed_on_ = want_on;
  if (want_on) {
    this->brightness_step_ = brightness_step;
    this->temperature_step_ = temperature_step;
    this->has_brightness_ = true;
    this->has_temperature_ = true;
  }
}

static int decode_step_magnitude(uint8_t options) {
  const int s = static_cast<int8_t>(options);
  if (s < 0)
    return -s > MAX_STEP ? MAX_STEP : -s;
  return s > MAX_STEP ? MAX_STEP : s;
}

void XiaomiLightbarLight::on_remote_command(uint8_t command, uint8_t options) {
  const int mag = decode_step_magnitude(options);
  switch (command) {
    case COMMAND_ON_OFF:
      this->assumed_on_ = !this->assumed_on_;
      break;
    case COMMAND_BRIGHTER:
      this->brightness_step_ = clamp_step(this->brightness_step_ + mag);
      this->has_brightness_ = true;
      break;
    case COMMAND_DIMMER:
      this->brightness_step_ = clamp_step(this->brightness_step_ - mag);
      this->has_brightness_ = true;
      break;
    case COMMAND_COOLER:
      this->temperature_step_ = clamp_step(this->temperature_step_ + mag);
      this->has_temperature_ = true;
      break;
    case COMMAND_WARMER:
      this->temperature_step_ = clamp_step(this->temperature_step_ - mag);
      this->has_temperature_ = true;
      break;
    case COMMAND_RESET:
      // The bar resets to its own medium brightness / warm value, which is not
      // worth guessing; the next absolute write recalibrates both axes.
      this->has_brightness_ = false;
      this->has_temperature_ = false;
      break;
    default:
      return;
  }
  ESP_LOGD(TAG, "Remote command 0x%02X (options %u) for 0x%06X", command, options,
           (unsigned) this->light_serial_);
  this->publish_state_();
}

void XiaomiLightbarLight::publish_state_() {
  if (this->state_ == nullptr)
    return;
  light::LightColorValues values = this->state_->current_values;
  values.set_color_mode(light::ColorMode::COLOR_TEMPERATURE);
  values.set_state(this->assumed_on_);
  if (this->has_brightness_)
    values.set_brightness(this->brightness_step_ / static_cast<float>(MAX_STEP));
  if (this->has_temperature_)
    values.set_color_temperature(step_to_mireds(this->temperature_step_));
  this->state_->set_external_state(values);
}

void XiaomiLightbarLight::request_resync() {
  if (this->state_ != nullptr && this->state_->current_values.is_on()) {
    this->apply_state_(this->state_, true);
  } else {
    this->has_brightness_ = false;
    this->has_temperature_ = false;
  }
}

void XiaomiLightbarLight::toggle_internal_state() {
  this->assumed_on_ = !this->assumed_on_;
  ESP_LOGD(TAG, "Toggled internal state of 0x%06X to %s", this->light_serial_,
           this->assumed_on_ ? "ON" : "OFF");
  this->publish_state_();
}

}  // namespace xiaomi_lightbar
}  // namespace esphome
