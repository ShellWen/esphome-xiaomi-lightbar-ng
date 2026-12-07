#include "lightbar_event.h"

#include "esphome/core/log.h"

namespace esphome {
namespace xiaomi_lightbar {

static const char *const TAG = "xiaomi_lightbar.event";

void XiaomiLightbarEvent::dump_config() {
  ESP_LOGCONFIG(TAG, "Xiaomi Lightbar Remote '%s'", this->get_name().c_str());
  ESP_LOGCONFIG(TAG, "  Serial: 0x%06X", (unsigned) this->get_serial());
  if (this->get_forward_to().has_value())
    ESP_LOGCONFIG(TAG, "  Forward to: 0x%06X", (unsigned) *this->get_forward_to());
}

void XiaomiLightbarEvent::on_command(uint8_t command, uint8_t options) {
  const char *action;
  switch (command) {
    case COMMAND_ON_OFF:
      action = "press";
      break;
    case COMMAND_BRIGHTER:
      action = "turn_clockwise";
      break;
    case COMMAND_DIMMER:
      action = "turn_counterclockwise";
      break;
    case COMMAND_COOLER:
      action = "press_turn_clockwise";
      break;
    case COMMAND_WARMER:
      action = "press_turn_counterclockwise";
      break;
    case COMMAND_RESET:
      action = "hold";
      break;
    default:
      return;
  }

  const std::string action_str(action);
  this->trigger(action_str);  // fires the event entity + on_event automations

  // Rotation triggers get the positive step count (1..15); negative two's
  // complement options (0xFF == -1, 0xFE == -2, ...) are converted to magnitude.
  uint8_t step = 0;
  if (command >= COMMAND_COOLER && command <= COMMAND_DIMMER) {
    const int signed_opt = static_cast<int8_t>(options);
    const int mag = signed_opt < 0 ? -signed_opt : signed_opt;
    step = static_cast<uint8_t>(mag > 15 ? 15 : mag);
  }
  auto it = this->action_triggers_.find(action_str);
  if (it != this->action_triggers_.end()) {
    for (auto *trigger : it->second)
      trigger->trigger(step);
  }
}

}  // namespace xiaomi_lightbar
}  // namespace esphome
