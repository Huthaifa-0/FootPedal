// Host unit tests: mapping engine, input-state ownership, config validation.
#include <cstdint>
#include "test_common.h"
#include "../../firmware/FootPedal/src/actions/mapping_engine.h"
#include "../../firmware/FootPedal/src/config/config_defaults.h"
#include "../../firmware/FootPedal/src/config/config_validation.h"

using namespace footpedal;
namespace h = footpedal::hid;

static PedalTransitions press(uint8_t pedal) { PedalTransitions t; t.pressedMask = 1u << pedal; return t; }
static PedalTransitions release(uint8_t pedal) { PedalTransitions t; t.releasedMask = 1u << pedal; return t; }

static bool hasKey(const KeyboardReport& r, uint8_t usage) {
  for (uint8_t k : r.keys) if (k == usage) return true;
  return false;
}
static int keyCount(const KeyboardReport& r) {
  int n = 0; for (uint8_t k : r.keys) if (k) ++n; return n;
}
static bool emptyKeyboard(const KeyboardReport& r) { return r.modifiers == 0 && keyCount(r) == 0; }

static DeviceConfig configOf(Action a0, Action a1, Action a2) {
  DeviceConfig c;
  c.schemaVersion = kConfigSchemaVersion;
  c.pedals[0] = PedalMapping{true, a0};
  c.pedals[1] = PedalMapping{true, a1};
  c.pedals[2] = PedalMapping{true, a2};
  return c;
}

struct Rig {
  InputState s;
  MappingEngine e{s};
  explicit Rig(const DeviceConfig& c) { e.setConfig(c); }
};

// --- Keyboard -------------------------------------------------------------

static void defaults_are_shift_ctrl_alt() {
  Rig r(defaultConfig());
  r.e.apply(press(0));
  CHECK(r.s.keyboardReport().modifiers == h::kModLeftShift);
  CHECK(keyCount(r.s.keyboardReport()) == 0);  // modifier usage goes to modifier byte
  r.e.apply(press(1)); r.e.apply(press(2));
  CHECK(r.s.keyboardReport().modifiers == (h::kModLeftShift | h::kModLeftCtrl | h::kModLeftAlt));
  r.e.apply(release(0)); r.e.apply(release(1)); r.e.apply(release(2));
  CHECK(emptyKeyboard(r.s.keyboardReport()));
}

static void combination_press_and_release() {
  Rig r(configOf(keyAction(h::kKeyA + 2 /*C*/, h::kModLeftCtrl), noAction(), noAction()));
  r.e.apply(press(0));
  KeyboardReport k = r.s.keyboardReport();
  CHECK(k.modifiers == h::kModLeftCtrl && hasKey(k, 0x06) && keyCount(k) == 1);
  r.e.apply(release(0));
  CHECK(emptyKeyboard(r.s.keyboardReport()));
}

static void shared_modifier_held_until_last_owner_releases() {
  Rig r(configOf(keyAction(h::kKeyLeftShift), keyAction(h::kKeyLeftShift), noAction()));
  r.e.apply(press(0)); r.e.apply(press(1));
  r.e.apply(release(0));
  CHECK(r.s.keyboardReport().modifiers == h::kModLeftShift);
  r.e.apply(release(1));
  CHECK(r.s.keyboardReport().modifiers == 0);
}

static void modifier_bit_and_modifier_usage_are_the_same_key() {
  // Pedal 1: Shift given as a usage. Pedal 2: Shift+Tab given as a modifier bit.
  Rig r(configOf(keyAction(h::kKeyLeftShift), keyAction(h::kKeyTab, h::kModLeftShift), noAction()));
  r.e.apply(press(0)); r.e.apply(press(1));
  r.e.apply(release(1));  // combination released first
  KeyboardReport k = r.s.keyboardReport();
  CHECK(k.modifiers == h::kModLeftShift);  // pedal 1 still owns Shift
  CHECK(!hasKey(k, h::kKeyTab));
  r.e.apply(release(0));
  CHECK(emptyKeyboard(r.s.keyboardReport()));
}

static void shared_ordinary_key_uses_one_slot() {
  Rig r(configOf(keyAction(h::kKeySpace), keyAction(h::kKeySpace), noAction()));
  r.e.apply(press(0)); r.e.apply(press(1));
  CHECK(keyCount(r.s.keyboardReport()) == 1 && hasKey(r.s.keyboardReport(), h::kKeySpace));
  r.e.apply(release(1));
  CHECK(hasKey(r.s.keyboardReport(), h::kKeySpace));
  r.e.apply(release(0));
  CHECK(emptyKeyboard(r.s.keyboardReport()));
}

static void three_different_keys_held_together() {
  Rig r(configOf(keyAction(h::kKeyUp), keyAction(h::kKeyDown), keyAction(h::kKeyEnter)));
  PedalTransitions all; all.pressedMask = 0x7;
  r.e.apply(all);
  KeyboardReport k = r.s.keyboardReport();
  CHECK(keyCount(k) == 3 && hasKey(k, h::kKeyUp) && hasKey(k, h::kKeyDown) && hasKey(k, h::kKeyEnter));
  r.e.apply(release(1));  // middle one released: remaining keys compacted, order kept
  k = r.s.keyboardReport();
  CHECK(k.keys[0] == h::kKeyUp && k.keys[1] == h::kKeyEnter && k.keys[2] == 0);
}

static void held_pedal_does_not_repeat() {
  Rig r(configOf(keyAction(h::kKeyA), noAction(), noAction()));
  r.e.apply(press(0));
  CHECK(r.s.consumeKeyboardChanged());
  PedalTransitions none;
  for (int i = 0; i < 1000; ++i) r.e.apply(none);
  CHECK(!r.s.consumeKeyboardChanged());
  CHECK(hasKey(r.s.keyboardReport(), h::kKeyA));
}

// --- Change notification --------------------------------------------------

static void changed_flag_only_when_report_changes() {
  Rig r(configOf(keyAction(h::kKeyLeftShift), keyAction(h::kKeyLeftShift), noAction()));
  r.e.apply(press(0));
  CHECK(r.s.consumeKeyboardChanged());
  CHECK(!r.s.consumeKeyboardChanged());  // consumed
  r.e.apply(press(1));                    // Shift already down
  CHECK(!r.s.consumeKeyboardChanged());
  r.e.apply(release(0));                  // still owned by pedal 2
  CHECK(!r.s.consumeKeyboardChanged());
  r.e.apply(release(1));
  CHECK(r.s.consumeKeyboardChanged());
}

// --- Mouse ----------------------------------------------------------------

static void mouse_button_press_release_and_sharing() {
  Rig r(configOf(mouseButtonAction(h::kMouseLeft), mouseButtonAction(h::kMouseLeft),
                 mouseButtonAction(h::kMouseRight)));
  r.e.apply(press(0));
  CHECK(r.s.mouseButtons() == h::kMouseLeft && r.s.consumeMouseButtonsChanged());
  r.e.apply(press(1)); r.e.apply(press(2));
  CHECK(r.s.mouseButtons() == (h::kMouseLeft | h::kMouseRight));
  r.e.apply(release(0));
  CHECK(r.s.mouseButtons() == (h::kMouseLeft | h::kMouseRight));
  r.e.apply(release(1)); r.e.apply(release(2));
  CHECK(r.s.mouseButtons() == 0);
}

static void keyboard_and_mouse_are_independent() {
  Rig r(configOf(keyAction(h::kKeyLeftCtrl), mouseButtonAction(h::kMouseLeft), noAction()));
  r.e.apply(press(0)); r.e.apply(press(1));
  CHECK(r.s.keyboardReport().modifiers == h::kModLeftCtrl && r.s.mouseButtons() == h::kMouseLeft);
  r.e.apply(release(1));
  CHECK(r.s.keyboardReport().modifiers == h::kModLeftCtrl && r.s.mouseButtons() == 0);
}

static void scroll_is_one_discrete_event_per_press() {
  Rig r(configOf(scrollAction(-3), scrollAction(2, 1), noAction()));
  int8_t v = 0, hz = 0;
  CHECK(!r.s.takeScroll(v, hz));
  r.e.apply(press(0));
  CHECK(r.s.takeScroll(v, hz) && v == -3 && hz == 0);
  CHECK(!r.s.takeScroll(v, hz));  // returns to zero after being taken
  PedalTransitions none; r.e.apply(none);
  CHECK(!r.s.takeScroll(v, hz));  // held: no repeat
  r.e.apply(release(0));
  CHECK(!r.s.takeScroll(v, hz));  // release does not scroll
  // Two presses before the transport takes the event: accumulated.
  r.e.apply(press(1)); r.e.apply(release(1)); r.e.apply(press(1));
  CHECK(r.s.takeScroll(v, hz) && v == 4 && hz == 2);
  CHECK(keyCount(r.s.keyboardReport()) == 0 && r.s.mouseButtons() == 0);
}

static void scroll_accumulation_is_clamped() {
  InputState s;
  for (int i = 0; i < 50; ++i) s.addScroll(10, -10);
  int8_t v = 0, hz = 0;
  CHECK(s.takeScroll(v, hz) && v == 127 && hz == -127);
}

// --- Disabled, none, config changes, clear ---------------------------------

static void disabled_and_none_do_nothing() {
  DeviceConfig c = configOf(keyAction(h::kKeyA), noAction(), mouseButtonAction(h::kMouseLeft));
  c.pedals[0].enabled = false;
  Rig r(c);
  PedalTransitions all; all.pressedMask = 0x3;
  r.e.apply(all);
  CHECK(emptyKeyboard(r.s.keyboardReport()) && r.s.mouseButtons() == 0);
  CHECK(!r.s.consumeKeyboardChanged() && !r.s.consumeMouseButtonsChanged());
}

static void config_change_while_held_releases_what_was_acquired() {
  Rig r(configOf(keyAction(h::kKeyLeftShift), noAction(), noAction()));
  r.e.apply(press(0));
  r.e.setConfig(configOf(keyAction(h::kKeySpace), noAction(), noAction()));
  r.e.apply(release(0));
  CHECK(emptyKeyboard(r.s.keyboardReport()));  // no stuck Shift
}

static void clear_all_releases_everything() {
  Rig r(configOf(keyAction(h::kKeyA, h::kModLeftGui), mouseButtonAction(h::kMouseMiddle), scrollAction(1)));
  PedalTransitions all; all.pressedMask = 0x7;
  r.e.apply(all);
  r.s.consumeKeyboardChanged(); r.s.consumeMouseButtonsChanged();
  r.s.clearAll();
  int8_t v = 0, hz = 0;
  CHECK(emptyKeyboard(r.s.keyboardReport()) && r.s.mouseButtons() == 0 && !r.s.takeScroll(v, hz));
  CHECK(r.s.consumeKeyboardChanged() && r.s.consumeMouseButtonsChanged());
  // Releasing after a clear must not underflow or re-press anything.
  PedalTransitions rel; rel.releasedMask = 0x7;
  r.e.apply(rel);
  CHECK(emptyKeyboard(r.s.keyboardReport()) && r.s.mouseButtons() == 0);
}

// --- Validation -----------------------------------------------------------

static void validation() {
  CHECK(validateConfig(defaultConfig()).ok());
  CHECK(validateConfig(hardwareTestConfig()).ok());

  DeviceConfig c = defaultConfig();
  c.schemaVersion = 2;
  CHECK(validateConfig(c).error == ConfigError::BadSchemaVersion);

  struct Case { Action a; ConfigError want; };
  Action unknown = noAction(); unknown.type = static_cast<ActionType>(9);
  Action kbWithMouse = keyAction(h::kKeyA); kbWithMouse.mouseButton = h::kMouseLeft;
  Action mouseWithKey = mouseButtonAction(h::kMouseLeft); mouseWithKey.key = h::kKeyA;
  Action noneWithData = noAction(); noneWithData.key = h::kKeyA;
  const Case cases[] = {
    {noAction(), ConfigError::Ok},
    {keyAction(h::kKeyF24), ConfigError::Ok},
    {keyAction(h::kKeyNone, h::kModLeftCtrl | h::kModLeftShift), ConfigError::Ok},
    {keyAction(h::kKeyRightGui), ConfigError::Ok},
    {mouseButtonAction(h::kMouseForward), ConfigError::Ok},
    {scrollAction(-10, 10), ConfigError::Ok},
    {unknown, ConfigError::UnknownActionType},
    {keyAction(h::kKeyNone), ConfigError::EmptyKeyboardAction},
    {keyAction(0x74), ConfigError::UnsupportedKey},
    {keyAction(0x03), ConfigError::UnsupportedKey},
    {mouseButtonAction(0), ConfigError::BadMouseButton},
    {mouseButtonAction(h::kMouseLeft | h::kMouseRight), ConfigError::BadMouseButton},
    {mouseButtonAction(0x20), ConfigError::BadMouseButton},
    {scrollAction(0, 0), ConfigError::BadScroll},
    {scrollAction(11), ConfigError::BadScroll},
    {scrollAction(0, -11), ConfigError::BadScroll},
    {kbWithMouse, ConfigError::UnusedFieldsNotZero},
    {mouseWithKey, ConfigError::UnusedFieldsNotZero},
    {noneWithData, ConfigError::UnusedFieldsNotZero},
  };
  for (const Case& k : cases) {
    if (validateAction(k.a) != k.want) {
      std::printf("  case type=%d key=0x%02x mods=0x%02x btn=0x%02x scroll=%d,%d -> got %s want %s\n",
                  (int)k.a.type, k.a.key, k.a.modifiers, k.a.mouseButton, k.a.scrollVertical,
                  k.a.scrollHorizontal, configErrorName(validateAction(k.a)), configErrorName(k.want));
      ++g_failures;
    }
  }

  // Per-pedal error reports which pedal; disabled pedals are validated too.
  c = defaultConfig();
  c.pedals[2].enabled = false;
  c.pedals[2].action = keyAction(0xFF);
  ValidationResult res = validateConfig(c);
  CHECK(res.error == ConfigError::UnsupportedKey && res.pedalIndex == 2);
}

int main() {
  RUN(defaults_are_shift_ctrl_alt);
  RUN(combination_press_and_release);
  RUN(shared_modifier_held_until_last_owner_releases);
  RUN(modifier_bit_and_modifier_usage_are_the_same_key);
  RUN(shared_ordinary_key_uses_one_slot);
  RUN(three_different_keys_held_together);
  RUN(held_pedal_does_not_repeat);
  RUN(changed_flag_only_when_report_changes);
  RUN(mouse_button_press_release_and_sharing);
  RUN(keyboard_and_mouse_are_independent);
  RUN(scroll_is_one_discrete_event_per_press);
  RUN(scroll_accumulation_is_clamped);
  RUN(disabled_and_none_do_nothing);
  RUN(config_change_while_held_releases_what_was_acquired);
  RUN(clear_all_releases_everything);
  RUN(validation);
  FINISH("mapping");
}
