// SPDX-License-Identifier: MIT
// hello_windows.cpp: the fifth example mod of our own (G46, proposal 0019 §5.4), in C++: two windows in GraceUI's
// desktop, with invented content:
//
//   - Nothing in DllMain but starting a thread of its own; GraceUI is found and called from that thread (D70).
//   - Two windows made with create_window, closed: a resizable notes window and a fixed ledger that takes Escape for
//     its own field. GraceUI draws their frames, title bars and close buttons, and places them in its area.
//   - Two hotkeys of GraceUI's, F7 and F8: each opens its window with open_window (the desktop with it, if it is
//     closed), or brings it to the front with the focus. The answer comes at once: granted, refused (an in-game panel
//     holds the controls) or not now.
//   - Each window's content drawn by its own headless Dear ImGui context (no backend, no hook, invariant 16), the two
//     sharing one atlas registered once as the mod's texture; each window's events fed to its own context by its
//     panel_id, so its button takes clicks and its field typing (graceui_imgui.hpp).
//   - A window resized by the player is drawn at its new size from the next frame; one closed stops being drawn.
//
// tools/grace-harness loads it, presses F7 and F8 and reads what it drew back from the game's frame (hello_windows.h).
#include <windows.h>

#include <cstdint>
#include <cstring>

#include "graceui_imgui.hpp"
#include "graceui_sys.hpp"
#include "hello_windows.h"
#include "imgui.h"

namespace {

ImVec4 colour(unsigned r, unsigned g, unsigned b) {
  return ImVec4(static_cast<float>(r) / 255.0f, static_cast<float>(g) / 255.0f, static_cast<float>(b) / 255.0f, 1.0f);
}

// One window of the mod's: its panel, its own context, its list, and what it shows.
struct Window {
  std::uint64_t panel = 0;
  ImGuiContext* context = nullptr;
  graceui::imgui::DrawList list;
  bool open = false;
  float width = 0.0f;
  float height = 0.0f;
  unsigned r = 0;
  unsigned g = 0;
  unsigned b = 0;
};

unsigned g_lamps = 0;           // the notes window's button: lamps lit
char g_ledger[64] = "Crossing";  // the ledger window's field

void notes_body() {
  ImGui::TextUnformatted("Lamps along the quay");
  ImGui::Separator();
  if (ImGui::Button("Light a lamp")) {
    ++g_lamps;
  }
  ImGui::Text("Lamps lit: %u", g_lamps);
  ImGui::TextUnformatted("Drag the corner to resize.");
}

void ledger_body() {
  ImGui::TextUnformatted("Ferry ledger");
  ImGui::Separator();
  ImGui::InputText("Entry", g_ledger, sizeof g_ledger);
  ImGui::TextUnformatted("Every entry here is invented.");
}

// One frame of a window's content, in its content's pixels, filling it.
void build(Window& w, void (*body)()) {
  ImGui::SetCurrentContext(w.context);
  ImGuiIO& io = ImGui::GetIO();
  io.DisplaySize = ImVec2(w.width, w.height);
  io.DeltaTime = 0.01f;
  ImGui::NewFrame();
  ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
  ImGui::SetNextWindowSize(ImVec2(w.width, w.height));
  ImGui::PushStyleColor(ImGuiCol_WindowBg, colour(w.r, w.g, w.b));
  ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
  ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
  ImGui::Begin("content", nullptr,
               ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);
  body();
  ImGui::End();
  ImGui::PopStyleVar(2);
  ImGui::PopStyleColor();
  ImGui::Render();
  w.list.build(*ImGui::GetDrawData(), w.width, w.height);
}

DWORD WINAPI windows_worker(LPVOID) {
  const graceui::Api api = graceui::Api::find(GRACEUI_SYS_LOAD, GRACEUI_SYS_TIMEOUT_MS);
  graceui::Mod mod;
  mod.id = HELLO_WINDOWS_ID;
  mod.name = HELLO_WINDOWS_NAME;
  mod.version = GRACEUI_VERSION_PACK(1, 0, 0);
  mod.floor = GRACEUI_VERSION_PACK(0, 2, 129);  // the first GraceUI with windows
  mod.caps = "panels textures hotkeys holder-events windows";
  GraceUiConnectAnswer answer{};
  if (!api || api.connect(mod, answer) != GRACEUI_OK || !api.has_cap(GRACEUI_CAP_WINDOWS)) {
    return 0;  // no GraceUI, an older one, or nothing can be drawn this session
  }
  const GraceUiConsumer me = answer.consumer;
  std::uint32_t notes_key = 0;
  std::uint32_t ledger_key = 0;
  if (api.register_hotkey(me, HELLO_WINDOWS_NOTES_ACTION, "Open the notes window", HELLO_WINDOWS_NOTES_KEY, 0,
                          notes_key) != GRACEUI_OK ||
      api.register_hotkey(me, HELLO_WINDOWS_LEDGER_ACTION, "Open the ledger window", HELLO_WINDOWS_LEDGER_KEY, 0,
                          ledger_key) != GRACEUI_OK) {
    return 0;
  }

  // Two contexts over one atlas, registered once in the mod's registration window, before its first submit.
  ImFontAtlas* atlas = IM_NEW(ImFontAtlas)();
  Window notes;
  Window ledger;
  notes.context = ImGui::CreateContext(atlas);
  ledger.context = ImGui::CreateContext(atlas);
  for (Window* w : {&notes, &ledger}) {
    ImGui::SetCurrentContext(w->context);
    graceui::imgui::prepare(ImGui::GetIO());
  }
  ImGui::SetCurrentContext(notes.context);
  atlas->AddFontDefaultBitmap();
  if (graceui::imgui::register_atlas(api, me, ImGui::GetIO()) == 0) {
    return 0;
  }

  GraceUiWindowDesc desc{};
  desc.size = sizeof desc;
  desc.flags = GRACEUI_WINDOW_RESIZABLE;
  desc.title = HELLO_WINDOWS_NOTES_TITLE;
  desc.title_length = std::strlen(HELLO_WINDOWS_NOTES_TITLE);
  desc.key = HELLO_WINDOWS_NOTES_KEYNAME;
  desc.key_length = std::strlen(HELLO_WINDOWS_NOTES_KEYNAME);
  desc.width = HELLO_WINDOWS_NOTES_WIDTH;
  desc.height = HELLO_WINDOWS_NOTES_HEIGHT;
  desc.min_width = 240;
  desc.min_height = 140;
  desc.anchor = GRACEUI_ANCHOR_CENTRE;
  if (api.create_window(me, desc, notes.panel) != GRACEUI_OK) {
    return 0;
  }
  desc = GraceUiWindowDesc{};
  desc.size = sizeof desc;
  desc.flags = GRACEUI_WINDOW_TAKES_ESCAPE;
  desc.title = HELLO_WINDOWS_LEDGER_TITLE;
  desc.title_length = std::strlen(HELLO_WINDOWS_LEDGER_TITLE);
  desc.key = HELLO_WINDOWS_LEDGER_KEYNAME;
  desc.key_length = std::strlen(HELLO_WINDOWS_LEDGER_KEYNAME);
  desc.width = HELLO_WINDOWS_LEDGER_WIDTH;
  desc.height = HELLO_WINDOWS_LEDGER_HEIGHT;
  desc.anchor = GRACEUI_ANCHOR_TOP_LEFT;
  desc.x = HELLO_WINDOWS_LEDGER_X;
  desc.y = HELLO_WINDOWS_LEDGER_Y;
  if (api.create_window(me, desc, ledger.panel) != GRACEUI_OK) {
    return 0;
  }
  notes.width = HELLO_WINDOWS_NOTES_WIDTH;
  notes.height = HELLO_WINDOWS_NOTES_HEIGHT;
  notes.r = HELLO_WINDOWS_NOTES_R;
  notes.g = HELLO_WINDOWS_NOTES_G;
  notes.b = HELLO_WINDOWS_NOTES_B;
  ledger.width = HELLO_WINDOWS_LEDGER_WIDTH;
  ledger.height = HELLO_WINDOWS_LEDGER_HEIGHT;
  ledger.r = HELLO_WINDOWS_LEDGER_R;
  ledger.g = HELLO_WINDOWS_LEDGER_G;
  ledger.b = HELLO_WINDOWS_LEDGER_B;
  // Each window's first list before it can open, so that it never shows empty.
  build(notes, &notes_body);
  api.submit(me, notes.panel, notes.list.view());
  build(ledger, &ledger_body);
  api.submit(me, ledger.panel, ledger.list.view());

  const auto window_of = [&](std::uint64_t panel) -> Window* {
    return panel == notes.panel ? &notes : panel == ledger.panel ? &ledger : nullptr;
  };
  for (;;) {
    GraceUiEvent event{};
    GraceUiStatus status = GRACEUI_OK;
    while ((status = api.poll(me, event)) == GRACEUI_OK && event.kind != GRACEUI_EVENT_NONE) {
      if (event.kind == GRACEUI_EVENT_HOTKEY) {
        Window* w = event.hotkey_id == notes_key ? &notes : event.hotkey_id == ledger_key ? &ledger : nullptr;
        GraceUiInputAnswer opened{};
        if (w != nullptr) {
          api.open_window(me, w->panel, opened);  // granted, or refused or not now: nothing more to do either way
        }
        continue;
      }
      Window* w = window_of(event.panel_id);
      if (w == nullptr) {
        continue;
      }
      if (event.kind == GRACEUI_EVENT_WINDOW) {
        switch (event.window_event) {
          case GRACEUI_WINDOW_OPENED:
          case GRACEUI_WINDOW_RESIZED:
            w->open = true;
            w->width = event.window_width;
            w->height = event.window_height;
            break;
          case GRACEUI_WINDOW_CLOSED: w->open = false; break;
          default: break;
        }
      }
      ImGui::SetCurrentContext(w->context);
      graceui::imgui::feed(ImGui::GetIO(), event);  // its keys, characters, pointer and pad, to its own context
    }
    if (status == GRACEUI_NOT_CONNECTED) {
      return 0;  // disconnected: nothing more to show
    }
    for (Window* w : {&notes, &ledger}) {
      if (w->open) {
        build(*w, w == &notes ? &notes_body : &ledger_body);
        if (!w->list.empty()) {
          api.submit(me, w->panel, w->list.view());
        }
      }
    }
    Sleep(10);
  }
}

}  // namespace

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID) {
  if (reason == DLL_PROCESS_ATTACH) {
    DisableThreadLibraryCalls(module);
    // It runs once the loader is done.
    const HANDLE thread = CreateThread(nullptr, 0, &windows_worker, nullptr, 0, nullptr);
    if (thread != nullptr) {
      CloseHandle(thread);
    }
  }
  return TRUE;
}
