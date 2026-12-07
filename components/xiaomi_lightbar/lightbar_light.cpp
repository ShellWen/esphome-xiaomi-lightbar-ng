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

void XiaomiLightbarLight::write_state(light::LightState *state) {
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
  if (want_on != this->assumed_on_) {
    this->parent_->send_command(this->light_serial_, COMMAND_ON_OFF);
    this->assumed_on_ = want_on;
  }

  if (!want_on)
    return;  // don't push brightness/temperature while the bar is off

  const uint8_t brightness_step =
      static_cast<uint8_t>(state->current_values.get_brightness() * MAX_STEP + 0.5f);
  if (!this->has_brightness_) {
    this->parent_->send_command(this->light_serial_, COMMAND_DIMMER, OPTION_SATURATE);
    this->parent_->send_command(this->light_serial_, COMMAND_BRIGHTER, brightness_step);
    this->brightness_step_ = brightness_step;
    this->has_brightness_ = true;
  } else if (brightness_step != this->brightness_step_) {
    if (brightness_step == 0 || brightness_step == MAX_STEP) {
      this->parent_->send_command(this->light_serial_, COMMAND_DIMMER, OPTION_SATURATE);
      this->parent_->send_command(this->light_serial_, COMMAND_BRIGHTER, brightness_step);
    } else if (brightness_step > this->brightness_step_) {
      this->parent_->send_command(this->light_serial_, COMMAND_BRIGHTER,
                                  brightness_step - this->brightness_step_);
    } else {
      const int delta = static_cast<int>(brightness_step) - static_cast<int>(this->brightness_step_);
      this->parent_->send_command(this->light_serial_, COMMAND_DIMMER,
                                  static_cast<uint8_t>(static_cast<int8_t>(delta)));
    }
    this->brightness_step_ = brightness_step;
  }

  const uint8_t temperature_step = mireds_to_step(state->current_values.get_color_temperature());
  if (!this->has_temperature_) {
    this->parent_->send_command(this->light_serial_, COMMAND_COOLER, OPTION_SATURATE);
    this->parent_->send_command(this->light_serial_, COMMAND_WARMER, temperature_step);
    this->temperature_step_ = temperature_step;
    this->has_temperature_ = true;
  } else if (temperature_step != this->temperature_step_) {
    if (temperature_step == 0 || temperature_step == MAX_STEP) {
      this->parent_->send_command(this->light_serial_, COMMAND_COOLER, OPTION_SATURATE);
      this->parent_->send_command(this->light_serial_, COMMAND_WARMER, temperature_step);
    } else if (temperature_step > this->temperature_step_) {
      this->parent_->send_command(this->light_serial_, COMMAND_COOLER,
                                  temperature_step - this->temperature_step_);
    } else {
      const int delta = static_cast<int>(temperature_step) - static_cast<int>(this->temperature_step_);
      this->parent_->send_command(this->light_serial_, COMMAND_WARMER,
                                  static_cast<uint8_t>(static_cast<int8_t>(delta)));
    }
    this->temperature_step_ = temperature_step;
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
  this->has_brightness_ = false;
  this->has_temperature_ = false;
  if (this->state_ != nullptr && this->state_->current_values.is_on())
    this->write_state(this->state_);
}

void XiaomiLightbarLight::toggle_internal_state() {
  this->assumed_on_ = !this->assumed_on_;
  ESP_LOGD(TAG, "Toggled internal state of 0x%06X to %s", this->light_serial_,
           this->assumed_on_ ? "ON" : "OFF");
  this->publish_state_();
}

}  // namespace xiaomi_lightbar
}  // namespace esphome
