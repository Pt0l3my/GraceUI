// abi.cpp: graceui.dll's exports (D73, invariant 15). No exception crosses any of them (D110): each answers through a
// catch-all, and everything they call in grace-host is noexcept besides. ABI 1's table is abi_table.cpp's.
//
// SAFETY: the raw pointers from callers here are the test exports' arguments, checked for null (and a struct's size
// against ours) and passed on with the capacity the caller gives; nothing else crosses the boundary.
#include "graceui.h"

#include "abi_table.h"
#include "grace/host/host.h"

#if defined(GRACEUI_TEST_EXPORTS)
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <thread>

#include "graceui_test.h"

namespace {

// A sized test struct is filled as the ABI's own structs are (D315, GraceUI 0.2.91): a full copy filled, then as much
// of it as the caller's `size` reaches written back, its size kept; 0 only below the struct's first form, `first`. So
// a harness built against an older graceui_test.h keeps reading every field it knows from a newer test DLL, and
// nothing past its own struct is written. `first` never moves: a struct that has never grown passes sizeof(T), and when
// one grows, its call passes offsetof(T, its first appended field) from then on, today's size, as GraceUiTestState's
// and GraceUiTestMenu's do (Engine's slice 10).
template <typename T, typename Fill>
uint32_t fill_sized(T* out, std::size_t first, Fill fill) {
  if (out == nullptr || out->size < first) {
    return 0;
  }
  T full{};
  full.size = static_cast<uint32_t>(sizeof(T));
  if (!fill(full)) {
    return 0;
  }
  const uint32_t size = out->size;
  std::memcpy(out, &full, std::min<std::size_t>(size, sizeof(T)));
  out->size = size;
  return 1;
}

}  // namespace
#endif

extern "C" {

GRACEUI_API uint32_t GraceUI_Version(void) {
  return GRACEUI_VERSION_PACK(GRACEUI_BUILD_MAJOR, GRACEUI_BUILD_MINOR, GRACEUI_BUILD_PATCH);
}

GRACEUI_API const void* GraceUI_RequestApi(uint32_t major) {
  try {
    // Every request, of any major, goes through the start (D71, D72): the first takes the mutex. Only the active copy
    // serves a table, and only ABI 1's.
    const grace::host::Copy copy = grace::host::request_start();
    return copy == grace::host::Copy::active && major == GRACEUI_ABI_MAJOR ? graceui::table1() : nullptr;
  } catch (...) {
    return nullptr;
  }
}

GRACEUI_API uint32_t GraceUI_ServeOnly(void) {
  try {
    return grace::host::serve_only();
  } catch (...) {
    return GRACEUI_FAULT;
  }
}

#if defined(GRACEUI_TEST_EXPORTS)

GRACEUI_API void GraceUI_Test_SetPanel(uint32_t on) {
  try {
    grace::host::test_set_panel(on != 0);
  } catch (...) {
  }
}

GRACEUI_API uint32_t GraceUI_Test_GetState(GraceUiTestState* out) {
  try {
    // GraceUI 0.1's struct ended before present_prologue (D175's).
    return fill_sized(out, offsetof(GraceUiTestState, present_prologue), [](GraceUiTestState& full) {
      grace::host::test_fill_state(full);
      return true;
    });
  } catch (...) {
    return 0;
  }
}

GRACEUI_API void GraceUI_Test_ResetCounters(void) {
  try {
    grace::host::test_reset_counters();
  } catch (...) {
  }
}

GRACEUI_API uint32_t GraceUI_Test_GetFrameCosts(GraceUiTestFrameCost* out, uint32_t capacity) {
  try {
    return out == nullptr ? 0 : grace::host::test_copy_frame_costs(out, capacity);
  } catch (...) {
    return 0;
  }
}

GRACEUI_API uint32_t GraceUI_Test_GetRecordCosts(uint32_t* out, uint32_t capacity) {
  try {
    return out == nullptr ? 0 : grace::host::test_copy_record_costs(out, capacity);
  } catch (...) {
    return 0;
  }
}

GRACEUI_API uint32_t GraceUI_Test_GetMenuFrameCosts(GraceUiTestFrameCost* out, uint32_t capacity) {
  try {
    return out == nullptr ? 0 : grace::host::test_copy_menu_frame_costs(out, capacity);
  } catch (...) {
    return 0;
  }
}

GRACEUI_API uint32_t GraceUI_Test_GetPanelFrameCosts(GraceUiTestFrameCost* out, uint32_t capacity) {
  try {
    return out == nullptr ? 0 : grace::host::test_copy_panel_frame_costs(out, capacity);
  } catch (...) {
    return 0;
  }
}

GRACEUI_API uint32_t GraceUI_Test_GetLogLine(uint32_t index, char* out, uint32_t capacity) {
  try {
    return out == nullptr ? 0 : grace::host::test_copy_log_line(index, out, capacity);
  } catch (...) {
    return 0;
  }
}

GRACEUI_API uint32_t GraceUI_Test_GetHookName(uint32_t index, char* out, uint32_t capacity) {
  try {
    return out == nullptr ? 0 : grace::host::test_copy_hook_name(index, out, capacity);
  } catch (...) {
    return 0;
  }
}

GRACEUI_API uint32_t GraceUI_Test_GetHookLead(uint32_t index, GraceUiTestHookLead* out) {
  try {
    return fill_sized(out, sizeof(GraceUiTestHookLead),
                      [&](GraceUiTestHookLead& full) { return grace::host::test_fill_hook_lead(index, full); });
  } catch (...) {
    return 0;
  }
}

GRACEUI_API uint32_t GraceUI_Test_RequestInput(uint32_t owner, uint32_t kind, uint32_t wants, GraceUiTestAnswer* out) {
  try {
    if (out == nullptr) {
      return 0;
    }
    grace::host::test_request_input(owner, kind, wants, *out);
    return 1;
  } catch (...) {
    return 0;
  }
}

GRACEUI_API uint32_t GraceUI_Test_ReleaseInput(uint32_t owner) {
  try {
    return grace::host::test_release_input(owner) ? 1 : 0;
  } catch (...) {
    return 0;
  }
}

GRACEUI_API void GraceUI_Test_SetWorld(uint32_t flags) {
  try {
    grace::host::test_set_world(flags);
  } catch (...) {
  }
}

GRACEUI_API void GraceUI_Test_SetCaret(int32_t x, int32_t y, int32_t height) {
  try {
    grace::host::test_set_caret(x, y, height);
  } catch (...) {
  }
}

GRACEUI_API void GraceUI_Test_SetFirstRequestDelay(uint32_t ms) {
  try {
    grace::host::test_set_first_request_delay(ms);
  } catch (...) {
  }
}

GRACEUI_API void GraceUI_Test_TurnOffRender(void) {
  try {
    grace::host::test_turn_off_render();
  } catch (...) {
  }
}

GRACEUI_API uint64_t GraceUI_Test_GetPanelPublished(uint64_t panel) {
  try {
    return grace::host::test_panel_published(panel);
  } catch (...) {
    return 0;
  }
}

GRACEUI_API uint32_t GraceUI_Test_GetMenu(GraceUiTestMenu* out) {
  try {
    // GraceUI 0.2.33's struct ended at focus_shown: a caller built against it still gets every field it knows (D242).
    return fill_sized(out, offsetof(GraceUiTestMenu, pad_mode), [](GraceUiTestMenu& full) {
      grace::host::test_fill_menu(full);
      return true;
    });
  } catch (...) {
    return 0;
  }
}

GRACEUI_API uint32_t GraceUI_Test_GetServer(GraceUiTestServer* out) {
  try {
    return fill_sized(out, sizeof(GraceUiTestServer), [](GraceUiTestServer& full) {
      grace::host::test_fill_server(full);
      return true;
    });
  } catch (...) {
    return 0;
  }
}

GRACEUI_API uint32_t GraceUI_Test_GetHeapGuard(GraceUiTestHeapGuard* out) {
  return fill_sized(out, sizeof(GraceUiTestHeapGuard), [](GraceUiTestHeapGuard& full) {
    grace::host::test_fill_heap_guard(full);  // noexcept, and waits for nothing
    return true;
  });
}

GRACEUI_API uint32_t GraceUI_Test_HeapGuardProbe(uint32_t kind, uint32_t raise) {
  return grace::host::test_heap_guard_probe(kind, raise);
}

GRACEUI_API uint32_t GraceUI_Test_HeapGuardHeld(uint64_t after, GraceUiTestHeapFound* out, uint32_t capacity) {
  return out == nullptr ? 0 : grace::host::test_heap_guard_held(after, out, capacity);
}

GRACEUI_API uint32_t GraceUI_Test_GetSetting(const char* key, char* out, uint32_t capacity) {
  try {
    return grace::host::test_copy_setting(key, out, capacity);
  } catch (...) {
    return 0;
  }
}

GRACEUI_API void GraceUI_Test_SetAntiCheatRecheck(uint32_t ms) {
  try {
    grace::host::test_set_recheck_ms(ms);
  } catch (...) {
  }
}

GRACEUI_API uint32_t GraceUI_Test_GetPairingCode(char* out, uint32_t capacity) {
  try {
    return grace::host::test_pairing_code(out, capacity);
  } catch (...) {
    return 0;
  }
}

GRACEUI_API void GraceUI_Test_SetNetworkAddresses(const uint8_t* addresses, uint32_t count) {
  try {
    grace::host::test_set_network_addresses(addresses, count);
  } catch (...) {
  }
}

GRACEUI_API uint32_t GraceUI_Test_InitStep(void) {
  try {
    return grace::host::test_init_step();
  } catch (...) {
    return 0;
  }
}

GRACEUI_API uint32_t GraceUI_Test_FrameStep(void) {
  try {
    return grace::host::test_frame_step();
  } catch (...) {
    return 0;
  }
}

GRACEUI_API uint64_t GraceUI_Test_LogCount(void) {
  try {
    return grace::host::test_log_count();
  } catch (...) {
    return 0;
  }
}

GRACEUI_API uint32_t GraceUI_Test_GetLogNumber(uint64_t number, char* out, uint32_t capacity) {
  try {
    return out == nullptr ? 0 : grace::host::test_copy_log_number(number, out, capacity);
  } catch (...) {
    return 0;
  }
}

GRACEUI_API uint32_t GraceUI_Test_MenuShows(const char* text) {
  try {
    return grace::host::test_menu_shows(text);
  } catch (...) {
    return 0;
  }
}

GRACEUI_API uint32_t GraceUI_Test_MenuPage(const char* space, const char* page) {
  try {
    return grace::host::test_menu_page(space, page);
  } catch (...) {
    return 2;
  }
}

GRACEUI_API uint32_t GraceUI_Test_GetDesktop(GraceUiTestDesktop* out) {
  try {
    return fill_sized(out, sizeof(GraceUiTestDesktop), [](GraceUiTestDesktop& full) {
      grace::host::test_fill_desktop(full);
      return true;
    });
  } catch (...) {
    return 0;
  }
}

GRACEUI_API uint32_t GraceUI_Test_GetWindow(uint64_t panel, float* out) {
  try {
    return grace::host::test_window(panel, out);
  } catch (...) {
    return 0;
  }
}

GRACEUI_API uint32_t GraceUI_Test_GetStanding(uint64_t panel, GraceUiTestStanding* out) {
  try {
    // One from before `under` (D554) is filled as far as it goes: a consumer's tests may be built with an older header.
    return fill_sized(out, offsetof(GraceUiTestStanding, under), [panel](GraceUiTestStanding& full) {
      grace::host::test_fill_standing(panel, full);
      return true;
    });
  } catch (...) {
    return 0;
  }
}

GRACEUI_API uint32_t GraceUI_Test_GetListBox(uint64_t panel, const char* id, float* out) {
  try {
    return grace::host::test_list_box(panel, id, out);
  } catch (...) {
    return 0;
  }
}

GRACEUI_API uint32_t GraceUI_Test_GetMenuBounds(const char* name, float* out) {
  try {
    return grace::host::test_menu_bounds(name, out);
  } catch (...) {
    return 0;
  }
}

GRACEUI_API uint32_t GraceUI_Test_GetTopic(const char* topic, char* out, uint32_t capacity) {
  try {
    return grace::host::test_copy_topic(topic, out, capacity);
  } catch (...) {
    return 0;
  }
}

GRACEUI_API void GraceUI_Test_SetAtlasLimit(uint32_t side) {
  try {
    grace::host::test_set_atlas_limit(side);
  } catch (...) {
  }
}

GRACEUI_API void GraceUI_Test_SetCodePage(uint32_t code_page) {
  try {
    grace::host::test_set_code_page(code_page);
  } catch (...) {
  }
}

GRACEUI_API void GraceUI_Test_Pad(uint32_t user, uint32_t buttons) {
  try {
    grace::host::test_pad(user, static_cast<std::uint16_t>(buttons));
  } catch (...) {
  }
}

GRACEUI_API void GraceUI_Test_PadState(uint32_t user, uint32_t buttons, uint32_t left_trigger, uint32_t right_trigger,
                                       int32_t left_x, int32_t left_y, int32_t right_x, int32_t right_y) {
  try {
    const auto axis = [](int32_t v) { return static_cast<std::int16_t>(std::clamp<int32_t>(v, -32768, 32767)); };
    grace::host::test_pad_state(user, static_cast<std::uint16_t>(buttons),
                                static_cast<std::uint8_t>(std::min<uint32_t>(left_trigger, 255)),
                                static_cast<std::uint8_t>(std::min<uint32_t>(right_trigger, 255)), axis(left_x),
                                axis(left_y), axis(right_x), axis(right_y));
  } catch (...) {
  }
}

GRACEUI_API uint32_t GraceUI_Test_PadRead(uint32_t user, uint32_t buttons, uint32_t* packet) {
  try {
    if (packet == nullptr) {
      return 0;
    }
    return grace::host::test_pad_read(user, static_cast<std::uint16_t>(buttons), *packet);
  } catch (...) {
    return 0;
  }
}

GRACEUI_API uint32_t GraceUI_Test_GetInput(GraceUiTestInput* out) {
  try {
    // GraceUI 0.1's struct ended before passed_presses (D175's).
    return fill_sized(out, offsetof(GraceUiTestInput, passed_presses), [](GraceUiTestInput& full) {
      grace::host::test_fill_input(full);
      return true;
    });
  } catch (...) {
    return 0;
  }
}

GRACEUI_API uint32_t GraceUI_Test_GetChars(uint32_t* out, uint32_t capacity) {
  try {
    return out == nullptr ? 0 : grace::host::test_copy_chars(out, capacity);
  } catch (...) {
    return 0;
  }
}

GRACEUI_API uint32_t GraceUI_Test_GetInputCosts(uint32_t kind, uint32_t* out, uint32_t capacity) {
  try {
    return out == nullptr ? 0 : grace::host::test_copy_input_costs(kind, out, capacity);
  } catch (...) {
    return 0;
  }
}

GRACEUI_API void GraceUI_Test_RefuseModuleLists(uint32_t times) {
  grace::host::test_refuse_module_lists(times);
}

GRACEUI_API uint32_t GraceUI_Test_OpenFiles(const wchar_t* path) {
  try {
    if (path == nullptr || path[0] == L'\0') {
      return 0;
    }
    const auto* const file = new std::filesystem::path(path);  // the thread's, until the process ends
    std::thread([file] {
      for (;;) {
        std::ifstream in(*file, std::ios::binary);
      }
    }).detach();
    return 1;
  } catch (...) {
    return 0;
  }
}

GRACEUI_API void GraceUI_Test_SetAntiCheatNames(const wchar_t* module_prefix, const wchar_t* parent_name) {
  try {
    grace::host::test_set_anti_cheat_names(module_prefix, parent_name);
  } catch (...) {
  }
}

GRACEUI_API void GraceUI_Test_SetSteamModule(const wchar_t* module_name) {
  try {
    grace::host::test_set_steam_module(module_name);
  } catch (...) {
  }
}

GRACEUI_API uint32_t GraceUI_Test_GetNotice(uint32_t index, GraceUiTestNotice* out) {
  try {
    return fill_sized(out, sizeof(GraceUiTestNotice),
                      [&](GraceUiTestNotice& full) { return grace::host::test_copy_notice(index, full); });
  } catch (...) {
    return 0;
  }
}

GRACEUI_API void GraceUI_Test_ClearNotices(void) {
  try {
    grace::host::test_clear_notices();
  } catch (...) {
  }
}

GRACEUI_API uint32_t GraceUI_Test_GetConsumer(uint32_t index, GraceUiTestConsumer* out) {
  try {
    return fill_sized(out, sizeof(GraceUiTestConsumer),
                      [&](GraceUiTestConsumer& full) { return grace::host::test_copy_consumer(index, full); });
  } catch (...) {
    return 0;
  }
}

#endif  // GRACEUI_TEST_EXPORTS

}  // extern "C"
