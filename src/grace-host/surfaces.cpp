// surfaces.cpp: S10.4.c's slots of ABI 1 behind the DLL's abi files (host.h's abi1 functions): textures and faces in
// their registration windows and budgets, glyph tables, panels and their draw lists, input through the one holder, and
// the world-state providers' claims. The rules are grace-abi's (panels.h, drawlist.h, registry.h, world.h); this file
// applies them to the session and logs, once, what a mod is refused. Nothing here reads a mod's memory: the DLL's abi
// files copy it, through the functions they pass.
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <new>
#include <string>
#include <string_view>

#include "desktop.h"
#include "display.h"
#include "draw.h"
#include "draw_atlas.h"
#include "draw_capture.h"
#include "grace/abi/drawlist.h"
#include "grace/abi/face_edge.h"
#include "grace/abi/font_check.h"
#include "grace/abi/panels.h"
#include "grace/abi/present.h"
#include "grace/abi/registry.h"
#include "grace/abi/text.h"
#include "grace/abi/world.h"
#include "grace/host/host.h"
#include "grace/protocol/codec.h"
#include "grace/spaces/registry.h"
#include "hooks.h"
#include "input.h"
#include "lists.h"
#include "log.h"
#include "menu.h"
#include "session.h"
#include "sheets.h"
#include "spaces.h"
#include "standing.h"
#include "state.h"
#include "steam.h"
#include "taps.h"
#include "wake.h"

namespace grace::host::abi1 {
namespace {

// What every S10.4.c slot answers before its own work: the mod's number, or 0 with the status in `status`.
std::uint32_t admitted(GraceUiConsumer consumer, GraceUiStatus& status) noexcept {
  const std::uint32_t owner = session::consumers().owner_of(consumer);
  if (owner == 0) {
    status = GRACEUI_NOT_CONNECTED;
    return 0;
  }
  if (session::inactive() != grace::abi::Inactive::none) {
    status = GRACEUI_INACTIVE;  // the notice-only mode draws no panel and takes no input (D88)
    return 0;
  }
  status = GRACEUI_OK;
  return owner;
}

// The same for a slot that draws or takes input: none of them has anything to act on where there is no game (D408).
std::uint32_t admitted_in_game(GraceUiConsumer consumer, GraceUiStatus& status) noexcept {
  const std::uint32_t owner = admitted(consumer, status);
  if (owner != 0 && state::serve_only()) {
    status = GRACEUI_INACTIVE;
    return 0;
  }
  return owner;
}

// The mod's id, for a log line or a holder's name.
void id_of(std::uint32_t owner, char (&out)[GRACEUI_ID_MAX + 1]) noexcept {
  grace::abi::ConsumerInfo info;
  if (session::consumers().info_of(owner, info)) {
    std::memcpy(out, info.id, sizeof out);
  } else {
    std::memcpy(out, "a mod", 6);
  }
}

// A refused draw list is logged once for each connection of a mod (D76).
constinit std::atomic<GraceUiConsumer> g_list_refusal_logged[grace::abi::kMaxConsumers] = {};

void log_list_refusal(GraceUiConsumer consumer, std::uint32_t owner, const char* why) noexcept {
  state::lists_refused.fetch_add(1, std::memory_order_relaxed);
  std::atomic<GraceUiConsumer>& logged = g_list_refusal_logged[(owner - 1) % grace::abi::kMaxConsumers];
  if (logged.exchange(consumer, std::memory_order_relaxed) == consumer) {
    return;
  }
  char id[GRACEUI_ID_MAX + 1];
  id_of(owner, id);
  log_line("a draw list of %s was refused: %s (logged once for this mod)", id, why);
}

// After the World changed: the input half reads the newest combined claims itself (never `flags`, which another
// provider's call may already have replaced), so whichever provider settles last decides (D143, invariant 9).
void apply_world(std::uint32_t flags) noexcept {
  input::world_changed();
  if ((flags & GRACEUI_WORLD_ANTI_CHEAT) != 0) {
    spaces::close_for_anti_cheat("a world-state provider reports an anti-cheat");  // D78, D81, §7.2 item 1
  }
}

// A holder's event as its mod reads it (D176): the pointer moved from the back buffer's pixels into the holding
// panel's own, from its top-left corner.
static_assert(static_cast<std::uint32_t>(grace::input::MailKind::key) == GRACEUI_EVENT_KEY &&
              static_cast<std::uint32_t>(grace::input::MailKind::character) == GRACEUI_EVENT_CHARACTER &&
              static_cast<std::uint32_t>(grace::input::MailKind::pointer) == GRACEUI_EVENT_POINTER &&
              static_cast<std::uint32_t>(grace::input::MailKind::ended) == GRACEUI_EVENT_INPUT_ENDED &&
              static_cast<std::uint32_t>(grace::input::MailKind::pad) == GRACEUI_EVENT_PAD &&
              static_cast<std::uint32_t>(grace::input::MailKind::look) == GRACEUI_EVENT_LOOK);
static_assert(static_cast<std::uint32_t>(grace::input::Closed::released) == GRACEUI_CLOSED_RELEASED &&
              static_cast<std::uint32_t>(grace::input::Closed::menu_key) == GRACEUI_CLOSED_MENU_KEY &&
              static_cast<std::uint32_t>(grace::input::Closed::danger) == GRACEUI_CLOSED_DANGER &&
              static_cast<std::uint32_t>(grace::input::Closed::loading) == GRACEUI_CLOSED_LOADING &&
              static_cast<std::uint32_t>(grace::input::Closed::focus_lost) == GRACEUI_CLOSED_FOCUS_LOST &&
              static_cast<std::uint32_t>(grace::input::Closed::no_render) == GRACEUI_CLOSED_NO_RENDER &&
              static_cast<std::uint32_t>(grace::input::Closed::fault) == GRACEUI_CLOSED_FAULT &&
              static_cast<std::uint32_t>(grace::input::Closed::player) == GRACEUI_CLOSED_PLAYER);

void fill_holder_event(GraceUiConsumer consumer, const grace::input::Mail& mail, std::uint32_t dropped,
                       GraceUiEvent& out) noexcept {
  out.kind = static_cast<std::uint32_t>(mail.kind);
  out.key = mail.key;
  out.modifiers = mail.modifiers;
  out.pressed = mail.pressed;
  out.repeat = mail.repeat;
  out.code_point = mail.code_point;
  out.button = mail.button;
  out.button_event = mail.button_event;
  out.pad = mail.pad;
  out.why = mail.why;
  out.dropped = dropped;
  out.wheel_x = mail.wheel_x;
  out.wheel_y = mail.wheel_y;
  if (mail.panel != 0) {
    // A window's (ABI 1.16, G46): which window, what happened to it, and a pointer already in its content's pixels.
    out.panel_id = mail.panel;
    out.window_event = mail.window_event;
    out.window_why = mail.window_why;
    out.window_width = mail.width;
    out.window_height = mail.height;
    out.x = mail.x;
    out.y = mail.y;
    return;
  }
  if (mail.kind != grace::input::MailKind::pointer) {
    return;
  }
  std::uint32_t generation = 0;
  std::uint64_t panel = 0;
  grace::abi::PanelDesc desc;
  std::uint32_t index = 0;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  input::buffer_size(width, height);
  float x0 = 0.0f;
  float y0 = 0.0f;
  if (session::input_panel(generation, panel) && generation == mail.generation &&
      session::panels().find(consumer, panel, desc, index) == grace::abi::PanelResult::ok) {
    if (standing::stands(index, panel)) {
      standing::to_panel(index, panel, mail.x, mail.y, out.x, out.y);  // as it stands in the world (D519)
      return;
    }
    const grace::abi::Rect rect = grace::abi::place(desc, static_cast<float>(width), static_cast<float>(height));
    x0 = rect.x0;
    y0 = rect.y0;
  }
  out.x = mail.x - x0;
  out.y = mail.y - y0;
}

}  // namespace

GraceUiStatus register_texture(GraceUiConsumer consumer, std::uint32_t width, std::uint32_t height, CopyPixels copy,
                               const void* context, std::uint64_t& id) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_in_game(consumer, status);
  if (owner == 0) {
    return status;
  }
  grace::abi::Registry& registry = session::registry();
  registry.sweep();
  std::uint32_t slot = 0;
  switch (registry.begin_texture(consumer, width, height, slot)) {
    case grace::abi::Registered::ok: break;
    case grace::abi::Registered::invalid:
      refused("register_texture", "a size of 0 or beyond 4096 pixels");
      return GRACEUI_REFUSED;
    case grace::abi::Registered::late:
      refused("register_texture", "a texture after the mod's first submit (its registration window, D76)");
      return GRACEUI_TOO_LATE;
    case grace::abi::Registered::full:
      refused("register_texture", "over the mod's texture budget or the session's");
      return GRACEUI_FULL;
  }
  try {
    std::vector<unsigned char>& pixels = registry.texture_pixels(slot);
    pixels.resize(std::size_t{width} * height * 4);
    copy(context, pixels.data());
  } catch (...) {
    registry.abort_texture(slot);
    fault("register_texture");
    return GRACEUI_FAULT;
  }
  id = registry.commit_texture(slot);
  return GRACEUI_OK;
}

GraceUiStatus register_face(GraceUiConsumer consumer, float pixel_height, std::uint32_t flags,
                            std::uint64_t data_length, std::uint64_t range_count, CopyFace copy, const void* context,
                            std::uint32_t& id) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_in_game(consumer, status);
  if (owner == 0) {
    return status;
  }
  if (data_length < 12 || data_length > grace::abi::kFaceBytesMax || range_count > grace::abi::kFaceRangesMax) {
    refused("register_face", "a font file of no size or over 4 MiB, or more ranges than a face takes");
    return GRACEUI_REFUSED;
  }
  grace::abi::ConsumerInfo info;
  const bool eldennet = session::consumers().info_of(owner, info) && std::string_view(info.id) == "eldennet";
  grace::abi::Registry& registry = session::registry();
  const bool edged = (flags & GRACEUI_FACE_EDGE) != 0;
  std::uint32_t slot = 0;
  switch (registry.begin_face(consumer, eldennet ? grace::abi::kFacesEldenNet : grace::abi::kFacesPerMod,
                              pixel_height, slot, (flags & GRACEUI_FACE_SCALED) != 0, edged,
                              (flags & GRACEUI_FACE_SMALLER) != 0)) {
    case grace::abi::Registered::ok: break;
    case grace::abi::Registered::invalid:
      refused("register_face", "a size outside 6 to 128 pixels");
      return GRACEUI_REFUSED;
    case grace::abi::Registered::late:
      refused("register_face", "a face after the overlay's warm-up: the atlas is baked once (D80)");
      return GRACEUI_TOO_LATE;
    case grace::abi::Registered::full:
      refused("register_face", "over the mod's faces or the session's");
      return GRACEUI_FULL;
  }
  try {
    std::vector<unsigned char>& data = registry.face_data(slot);
    std::vector<std::uint32_t>& ranges = registry.face_ranges(slot);
    data.resize(static_cast<std::size_t>(data_length));
    ranges.assign(range_count == 0 ? 0 : static_cast<std::size_t>(range_count) * 2 + 1, 0u);
    copy(context, data.data(), range_count == 0 ? nullptr : ranges.data());
    // The checks run on GraceUI's own copy, which the mod can no longer change.
    if (!grace::abi::valid_font(data.data(), data.size()) ||
        (range_count != 0 && !grace::abi::valid_ranges(ranges.data(), range_count))) {
      registry.abort_face(slot);
      refused("register_face", "not a TrueType or OpenType file, or ranges a face does not take");
      return GRACEUI_REFUSED;
    }
    if (range_count != 0) {
      ranges.back() = 0;  // Dear ImGui's form: the pairs, then 0
    }
    // Everything of the file that stb_truetype will read, before the atlas's bake gives it to it (D329).
    if (const char* fault = grace::abi::font_fault(data.data(), data.size())) {
      registry.abort_face(slot);
      const std::string why = std::string("a font stb_truetype could not read safely: ") + fault;
      refused("register_face", why.c_str());
      return GRACEUI_REFUSED;
    }
    // Its room in the shared atlas: the cells its glyphs in its ranges take at its size (D139 as amended, D329): the
    // bake can then never ask Dear ImGui for more than its largest texture holds.
    const std::uint64_t cells = grace::abi::face_cells(data.data(), data.size(),
                                                       range_count == 0 ? nullptr : ranges.data(), pixel_height);
    // Its soft edges' room beside them (D491): the same whatever its size. Its smaller sizes (D548) are not counted: they
    // are the first to go where the atlas is full, and the face is there without them.
    const std::uint64_t edges =
        edged ? grace::abi::edge_area(data.data(), data.size(), range_count == 0 ? nullptr : ranges.data()) : 0;
    if (registry.reserve_area(slot, grace::abi::face_area(cells, pixel_height) + edges, eldennet) !=
        grace::abi::Registered::ok) {
      registry.abort_face(slot);
      refused("register_face", "a face larger than the room left in the shared atlas (its glyphs at its size)");
      return GRACEUI_FULL;
    }
  } catch (...) {
    registry.abort_face(slot);
    fault("register_face");
    return GRACEUI_FAULT;
  }
  id = registry.commit_face(slot);
  if (id == 0) {
    registry.abort_face(slot);
    refused("register_face", "a face after the overlay's warm-up: the atlas is baked once (D80)");
    return GRACEUI_TOO_LATE;
  }
  return GRACEUI_OK;
}

GraceUiStatus glyph_table(GraceUiConsumer consumer, std::uint32_t face_id, GraceUiGlyphTable& out) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  if (admitted_in_game(consumer, status) == 0) {
    return status;
  }
  if (atlas::generation() == 0) {
    return GRACEUI_NOT_READY;
  }
  if (!atlas::glyph_table(face_id, out)) {
    refused("glyph_table", "a face the shared atlas does not hold");
    return GRACEUI_REFUSED;
  }
  return GRACEUI_OK;
}

GraceUiStatus create_panel(GraceUiConsumer consumer, const grace::abi::PanelDesc& desc, std::uint64_t& id) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  if (admitted_in_game(consumer, status) == 0) {
    return status;
  }
  switch (session::panels().create(consumer, desc, id)) {
    case grace::abi::PanelResult::ok: return GRACEUI_OK;
    case grace::abi::PanelResult::full:
      refused("create_panel", "the mod's panels or the session's are as many as GraceUI takes");
      return GRACEUI_FULL;
    default:
      refused("create_panel", "an unknown layer, anchor or flag, or bounds that are not finite or 1 to 16384 pixels");
      return GRACEUI_REFUSED;
  }
}

namespace {

// Whether `panel` is one of the mod's windows (G46): a panel made by create_window, which GraceUI places.
bool is_window(GraceUiConsumer consumer, std::uint64_t panel) noexcept {
  grace::abi::PanelDesc desc;
  std::uint32_t index = 0;
  return session::panels().find(consumer, panel, desc, index) == grace::abi::PanelResult::ok &&
         (desc.flags & grace::abi::kPanelWindow) != 0;
}

}  // namespace

GraceUiStatus set_panel_bounds(GraceUiConsumer consumer, std::uint64_t panel,
                               const grace::abi::PanelDesc& desc) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_in_game(consumer, status);
  if (owner == 0) {
    return status;
  }
  if (is_window(consumer, panel)) {
    // A window's size and first place within GraceUI's area (proposal 0019 §5.1); its layer and flags are GraceUI's.
    grace::abi::PanelDesc bounds = desc;
    bounds.layer = GRACEUI_LAYER_PANEL;
    bounds.flags = 0;
    if (!grace::abi::valid_panel(bounds) ||
        !desk::set_bounds(static_cast<std::uint16_t>(owner), panel, bounds)) {
      refused("set_panel_bounds", "a window's bounds that are not finite or 1 to 16384 pixels, or an unknown anchor");
      return GRACEUI_REFUSED;
    }
    return GRACEUI_OK;
  }
  const bool list = lists::has_list(static_cast<std::uint32_t>((panel & 0xFFu) - 1), panel);  // its size: GraceUI's (D520)
  switch (session::panels().set_bounds(consumer, panel, desc, false, list)) {
    case grace::abi::PanelResult::ok: return GRACEUI_OK;
    case grace::abi::PanelResult::unknown:
      refused("set_panel_bounds", "a panel that is not the mod's");
      return GRACEUI_REFUSED;
    default:
      refused("set_panel_bounds", "bounds that are not finite or 1 to 16384 pixels, an unknown anchor, or a layer or "
                                  "flags other than the panel's own");
      return GRACEUI_REFUSED;
  }
}

// Windows (ABI 1.16, G46, proposal 0019 §5): a panel GraceUI places in its desktop, made closed, and opened with the
// desktop's holder, the menu's.
GraceUiStatus create_window(GraceUiConsumer consumer, const grace::desktop::WindowSpec& given,
                            std::uint64_t& id) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_in_game(consumer, status);
  if (owner == 0) {
    return status;
  }
  grace::abi::ConsumerInfo info;
  if (!session::consumers().info_of(owner, info) || info.abi_minor < 16) {
    refused("create_window", "a mod built for an ABI before 1.16, whose events cannot carry a window's");
    return GRACEUI_REFUSED;
  }
  grace::abi::PanelDesc desc;
  desc.layer = GRACEUI_LAYER_PANEL;
  desc.anchor = GRACEUI_ANCHOR_TOP_LEFT;
  desc.flags = GRACEUI_PANEL_TAKES_INPUT;
  desc.width = given.width;
  desc.height = given.height;
  switch (session::panels().create(consumer, desc, id, true)) {
    case grace::abi::PanelResult::ok: break;
    case grace::abi::PanelResult::full:
      refused("create_window", "the mod's panels or the session's are as many as GraceUI takes");
      return GRACEUI_FULL;
    default:
      refused("create_window", "a size that is not finite or 1 to 16384 pixels");
      return GRACEUI_REFUSED;
  }
  grace::desktop::WindowSpec spec = given;
  spec.owner = owner;
  spec.id = id;
  const std::string_view name(info.name, ::strnlen(info.name, sizeof info.name));
  if (spec.title.empty()) {
    spec.title = name.substr(0, grace::desktop::kTitleBytes);  // the mod's name, if it gives none (§2.2)
  }
  const std::string_view mod_id(info.id, ::strnlen(info.id, sizeof info.id));
  if (!desk::add(static_cast<std::uint16_t>(owner), consumer, mod_id, spec)) {
    session::panels().remove(consumer, id);
    id = 0;
    refused("create_window", "a window's spec GraceUI does not take: its key used by another of the mod's windows, "
                             "least and greatest sizes that cross, or an unknown anchor");
    return GRACEUI_REFUSED;
  }
  return GRACEUI_OK;
}

GraceUiStatus open_window(GraceUiConsumer consumer, std::uint64_t panel, GraceUiInputAnswer& out) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_in_game(consumer, status);
  if (owner == 0) {
    return status;
  }
  if (!is_window(consumer, panel)) {
    refused("open_window", "a panel that is not one of the mod's windows");
    return GRACEUI_REFUSED;
  }
  out.answer = GRACEUI_INPUT_GRANTED;
  if (!menu::ready()) {
    out.answer = GRACEUI_INPUT_NOT_NOW;
    out.why = GRACEUI_NOT_NOW_NOT_READY;  // GraceUI's menu, the desktop's ground, is not ready or is off
    return GRACEUI_OK;
  }
  // The desktop is the menu's holder (§3.1): open already, the window joins it; closed, it opens as F5 opens it, with
  // the window in front, answered at once (invariant 17).
  std::uint32_t generation = 0;
  if (const grace::input::Holder holder = input::capture().holder();
      holder.kind == grace::input::Kind::menu && holder.owner == 0 && holder.phase == grace::input::Phase::active) {
    generation = holder.generation;
  } else {
    const grace::input::Request answer = input::request(0, grace::input::Kind::menu, grace::input::want_all);
    out.answer = static_cast<std::uint32_t>(answer.answer);
    switch (answer.answer) {
      case grace::input::Answer::granted: generation = answer.holder.generation; break;
      case grace::input::Answer::refused: {
        out.holder_kind = static_cast<std::uint32_t>(answer.holder.kind);
        char id[GRACEUI_ID_MAX + 1];
        id_of(answer.holder.owner, id);
        std::memcpy(out.holder, id, sizeof id < sizeof out.holder ? sizeof id : sizeof out.holder);
        out.holder[sizeof out.holder - 1] = '\0';
        return GRACEUI_OK;
      }
      case grace::input::Answer::not_now:
        out.why = static_cast<std::uint32_t>(answer.why) <= GRACEUI_NOT_NOW_GAME_MENU
                      ? static_cast<std::uint32_t>(answer.why)
                      : GRACEUI_NOT_NOW_NOT_READY;
        return GRACEUI_OK;
    }
  }
  desk::open(static_cast<std::uint16_t>(owner), panel, generation);
  return GRACEUI_OK;
}

// ---- open_page (ABI 1.20, D375): GraceUI's menu on one of the mod's own pages, its holder handing input over.

GraceUiStatus open_page(GraceUiConsumer consumer, std::string_view page, GraceUiInputAnswer& out) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_in_game(consumer, status);
  if (owner == 0) {
    return status;
  }
  if (session::notice_only()) {
    return GRACEUI_INACTIVE;  // no menu beside an anti-cheat (D81)
  }
  grace::abi::ConsumerInfo info;
  if (!session::consumers().info_of(owner, info) || info.abi_minor < 20) {
    refused("open_page", "a mod built for an ABI before 1.20, whose events cannot carry its holder's end by it");
    return GRACEUI_REFUSED;
  }
  std::string space;
  try {
    if (!grace::protocol::valid_id(page) || !spaces::registry().game_page(consumer, page, space)) {
      refused("open_page", "a page that is not one of the mod's own pages in the game's menu");
      return GRACEUI_REFUSED;
    }
  } catch (...) {
    fault("open_page");
    return GRACEUI_FAULT;
  }
  if (!menu::ready()) {
    out.answer = GRACEUI_INPUT_NOT_NOW;
    out.why = GRACEUI_NOT_NOW_NOT_READY;  // GraceUI's menu is not ready or is off: nothing done, the holder kept
    return GRACEUI_OK;
  }
  // Answered at once (invariant 17): the mod's own holder hands over in one step; another holder is never deposed.
  const grace::input::Request answer = input::hand_to_menu(static_cast<std::uint16_t>(owner));
  out.answer = static_cast<std::uint32_t>(answer.answer);
  switch (answer.answer) {
    case grace::input::Answer::granted: menu::open_page_target(space, page, answer.holder.generation); break;
    case grace::input::Answer::refused: {
      out.holder_kind = static_cast<std::uint32_t>(answer.holder.kind);
      char id[GRACEUI_ID_MAX + 1];
      id_of(answer.holder.owner, id);
      std::memcpy(out.holder, id, sizeof id < sizeof out.holder ? sizeof id : sizeof out.holder);
      out.holder[sizeof out.holder - 1] = '\0';
      break;
    }
    case grace::input::Answer::not_now:
      out.why = static_cast<std::uint32_t>(answer.why) <= GRACEUI_NOT_NOW_GAME_MENU ? static_cast<std::uint32_t>(answer.why)
                                                                                    : GRACEUI_NOT_NOW_NOT_READY;
      break;
  }
  return GRACEUI_OK;
}

// ---- Pictures (ABI 1.17, D369): draw_capture.cpp's service, for a mod built for 1.17, whose poll holds their ends.

GraceUiStatus capture(GraceUiConsumer consumer, const GraceUiCaptureRequest& request, std::uint64_t& ticket) noexcept {
  ticket = 0;
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_in_game(consumer, status);
  if (owner == 0) {
    return status;
  }
  grace::abi::ConsumerInfo info;
  if (!session::consumers().info_of(owner, info) || info.abi_minor < 17) {
    refused("capture", "a mod built for an ABI before 1.17, whose events cannot carry a capture's end");
    return GRACEUI_REFUSED;
  }
  const bool bytes = (request.flags & GRACEUI_CAPTURE_BYTES) != 0;
  grace::pictures::Crop crop{request.crop_x, request.crop_y, request.crop_w, request.crop_h};
  const bool cropped = (request.flags & GRACEUI_CAPTURE_CROP) != 0;
  if (bytes) {
    // For its bytes (ABI 1.18, D373): a mod built for 1.18, whose poll holds the length and which has take_capture;
    // no key read; its longer side as asked (0, or a request too small to hold it, asks 1,280).
    std::uint32_t side = 0;
    const std::uint32_t asked = request.longest_side;  // 0 from a request too small to hold it, as read_in filled it
    if (info.abi_minor < 18 || (request.flags & ~(GRACEUI_CAPTURE_CROP | GRACEUI_CAPTURE_BYTES)) != 0 ||
        !grace::pictures::bytes_side(asked, side)) {
      refused("capture", "a bytes capture from a mod built before ABI 1.18, or whose flags or side are not valid");
      return GRACEUI_REFUSED;
    }
    const GraceUiStatus status = capture::ask_bytes(consumer, owner, info.id, side, cropped ? &crop : nullptr, ticket);
    if (status == GRACEUI_REFUSED) {
      refused("capture", "a crop that is not valid");
    }
    return status;
  }
  const bool panel = (request.flags & GRACEUI_CAPTURE_PANEL) != 0;  // ABI 1.23 (D434): its pixels kept too
  if ((request.flags & ~(GRACEUI_CAPTURE_CROP | GRACEUI_CAPTURE_PANEL)) != 0 || (panel && info.abi_minor < 23) ||
      request.key == nullptr || request.key_length == 0 || request.key_length > grace::pictures::kKeyMax) {
    refused("capture", "a request whose flags or key are not valid");
    return GRACEUI_REFUSED;
  }
  const std::string_view key(request.key, static_cast<std::size_t>(request.key_length));
  status = capture::ask(consumer, owner, info.id, key, cropped ? &crop : nullptr, panel, ticket);
  if (status == GRACEUI_REFUSED) {
    refused("capture", "a key or a crop that is not valid, or the mod's pictures at their 256 MiB");
  }
  return status;
}

GraceUiStatus take_capture(GraceUiConsumer consumer, std::uint64_t ticket, std::uint8_t* buffer, std::uint64_t capacity,
                           std::uint64_t& length) noexcept {
  length = 0;
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_in_game(consumer, status);
  if (owner == 0) {
    return status;
  }
  grace::abi::ConsumerInfo info;
  if (!session::consumers().info_of(owner, info) || info.abi_minor < 18) {
    refused("take_capture", "a mod built for an ABI before 1.18, which asks for no capture's bytes");
    return GRACEUI_REFUSED;
  }
  status = capture::take_bytes(consumer, info.id, ticket, buffer, capacity, length);
  if (status == GRACEUI_REFUSED) {
    refused("take_capture", "a ticket not the mod's, or its bytes taken already or held past their 10 s");
  }
  return status;
}

namespace {

// A place refused is logged once for each connection of a mod: it comes once a frame.
constinit std::atomic<GraceUiConsumer> g_place_refusal_logged[grace::abi::kMaxConsumers] = {};

GraceUiStatus place_refused(GraceUiConsumer consumer, std::uint32_t owner, const char* why) noexcept {
  if (g_place_refusal_logged[(owner - 1) % grace::abi::kMaxConsumers].exchange(consumer, std::memory_order_relaxed) !=
      consumer) {
    refused("set_panel_place", why);
  }
  return GRACEUI_REFUSED;
}

constexpr grace::draw::Vec3 vec(const float (&v)[3]) noexcept { return {v[0], v[1], v[2]}; }

}  // namespace

GraceUiStatus set_panel_place(GraceUiConsumer consumer, std::uint64_t panel, const GraceUiPlace* place) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_in_game(consumer, status);
  if (owner == 0) {
    return status;
  }
  grace::abi::PanelDesc desc;
  std::uint32_t index = 0;
  if (session::panels().find(consumer, panel, desc, index) != grace::abi::PanelResult::ok ||
      (desc.flags & grace::abi::kPanelWindow) != 0) {
    return place_refused(consumer, owner, "a panel that is not the mod's, or a window (logged once for this mod)");
  }
  if (place == nullptr) {
    standing::lift(index, panel);
    return GRACEUI_OK;
  }
  grace::draw::WorldPlace at;
  at.camera = vec(place->camera);
  at.right = vec(place->camera_right);
  at.up = vec(place->camera_up);
  at.forward = vec(place->camera_forward);
  at.fov_y = place->fov_y;
  at.aspect = place->aspect;
  at.world_up = vec(place->world_up);
  at.beside = vec(place->beside);
  at.height = place->beside_height;
  at.radius = place->beside_radius;
  at.faces = vec(place->faces);
  grace::abi::ConsumerInfo info;
  const std::uint32_t minor = session::consumers().info_of(owner, info) ? info.abi_minor : 0;
  if (minor >= 30) {
    at.object_size = place->object_size;  // the word was reserved before ABI 1.30 (D539): an older mod's says nothing
  }
  static_assert(GRACEUI_FRONT_MAX == grace::draw::kFrontMost);
  for (std::uint32_t i = 0; minor >= 32 && i < place->front_count && i < GRACEUI_FRONT_MAX; ++i) {  // ABI 1.32 (D551)
    at.front.at[i] = grace::draw::Capsule{vec(place->front[i].a), vec(place->front[i].b), place->front[i].radius};
    at.front.count = i + 1;
  }
  if (place->flags != 0 || !grace::draw::valid_place(at)) {
    return place_refused(consumer, owner, "a place with a flag GraceUI does not know, a number that is not finite, "
                                          "directions that are not of length 1 or not at right angles, a field of "
                                          "view or a height that nobody has, a size outside 0.25 to 4, or something "
                                          "before it that is no rod of 0.01 to 2 (logged once "
                                          "for this mod)");
  }
  standing::place(index, panel, at, place->frame);
  return GRACEUI_OK;
}

GraceUiStatus set_panel_list(GraceUiConsumer consumer, std::uint64_t panel, std::string_view json,
                             bool take_away) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_in_game(consumer, status);
  if (owner == 0) {
    return status;
  }
  grace::abi::ConsumerInfo info;
  if (!session::consumers().info_of(owner, info) || info.abi_minor < 27) {
    refused("set_panel_list", "a mod built for an ABI before 1.27, whose events cannot say what was chosen");
    return GRACEUI_REFUSED;
  }
  grace::abi::PanelDesc desc;
  std::uint32_t index = 0;
  if (session::panels().find(consumer, panel, desc, index) != grace::abi::PanelResult::ok ||
      (desc.flags & grace::abi::kPanelWindow) != 0) {
    refused("set_panel_list", "a panel that is not the mod's, or a window");
    return GRACEUI_REFUSED;
  }
  // Whether the panel holds input now: its holder's input goes with the list, there and back.
  std::uint32_t generation = 0;
  std::uint64_t holding = 0;
  const auto holds = [&] {
    const grace::input::Holder holder = input::capture().holder();
    return session::input_panel(generation, holding) && holding == panel && holder.holds() &&
           holder.generation == generation;
  };
  try {
    if (take_away) {
      if (lists::has_list(index, panel)) {
        lists::take_away(index, panel);
        if (holds() && lists::let_go(generation)) {
          input::holder_mail()->enable(static_cast<std::uint16_t>(owner), consumer, generation);
          input::holder_mail_enabled(generation);
        }
      }
      return GRACEUI_OK;
    }
    if (session::present().has(index, panel)) {
      refused("set_panel_list", "a panel that a callback draws (set_on_present)");
      return GRACEUI_REFUSED;
    }
    const bool had = lists::has_list(index, panel);
    std::string why;
    if (!lists::give(consumer, owner, index, panel, json, why)) {
      refused("set_panel_list", why.c_str());
      return GRACEUI_REFUSED;
    }
    if (!had && holds()) {
      lists::granted(consumer, owner, index, panel, generation, false);  // told if it was told before
    }
  } catch (...) {
    fault("set_panel_list");
    return GRACEUI_FAULT;
  }
  if (session::consumers().owner_of(consumer) != owner) {
    lists::forget(consumer, owner);  // its mod disconnected on another thread meanwhile
    return GRACEUI_NOT_CONNECTED;
  }
  session::registry().close_window(consumer);  // as a first submit does (D76)
  return GRACEUI_OK;
}

GraceUiStatus set_pointer_list(GraceUiConsumer consumer, std::uint64_t panel) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_in_game(consumer, status);
  if (owner == 0) {
    return status;
  }
  if (panel != 0) {
    grace::abi::PanelDesc desc;
    std::uint32_t index = 0;
    if (session::panels().find(consumer, panel, desc, index) != grace::abi::PanelResult::ok ||
        !lists::has_list(index, panel)) {
      refused("set_pointer_list", "a panel that is not the mod's, or has no list (set_panel_list)");
      return GRACEUI_REFUSED;
    }
  }
  lists::point_at(owner, panel);
  if (session::consumers().owner_of(consumer) != owner) {
    lists::forget(consumer, owner);  // its mod disconnected on another thread meanwhile
    return GRACEUI_NOT_CONNECTED;
  }
  return GRACEUI_OK;
}

GraceUiStatus set_list_pictures(GraceUiConsumer consumer, const GraceUiPictureSheet* sheet) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_in_game(consumer, status);
  if (owner == 0) {
    return status;
  }
  if (sheet == nullptr) {
    sheets::take_away(consumer);
    return GRACEUI_OK;
  }
  const auto cell = [](std::uint32_t side, std::uint32_t of) { return side >= 16 && side <= 512 && side <= of; };
  if (sheet->width > GRACEUI_SHEET_SIDE_MAX || sheet->height > GRACEUI_SHEET_SIDE_MAX ||
      !cell(sheet->cell_width, sheet->width) || !cell(sheet->cell_height, sheet->height) ||
      sheet->row_bytes / 4 < sheet->width || sheet->pixels == nullptr) {
    refused("set_list_pictures", "a sheet too large, cells of no use in it, rows too short or no pixels");
    return GRACEUI_REFUSED;
  }
  try {
    // SAFETY: the mod's rows, each `width` pixels of `row_bytes`, are read during the call alone, as a texture's are.
    const std::size_t line = std::size_t{sheet->width} * 4;
    std::vector<std::uint8_t> pixels(line * sheet->height);
    for (std::uint32_t y = 0; y < sheet->height; ++y) {
      std::memcpy(pixels.data() + y * line, static_cast<const std::uint8_t*>(sheet->pixels) + std::size_t{y} * sheet->row_bytes, line);
    }
    status = sheets::give(consumer, grace::view::ListPictures{0, sheet->width, sheet->height, sheet->cell_width, sheet->cell_height},
                          std::move(pixels));
  } catch (...) {
    fault("set_list_pictures");
    return GRACEUI_FAULT;
  }
  if (status == GRACEUI_FULL) {
    refused("set_list_pictures", "every place for a sheet is another mod's");
    return status;
  }
  if (session::consumers().owner_of(consumer) != owner) {
    sheets::take_away(consumer);  // its mod disconnected on another thread meanwhile
    return GRACEUI_NOT_CONNECTED;
  }
  return status;
}

GraceUiStatus show_picture(GraceUiConsumer consumer, std::string_view key, std::uint32_t side,
                           std::uint64_t& texture) noexcept {
  texture = 0;
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_in_game(consumer, status);
  if (owner == 0) {
    return status;
  }
  grace::abi::ConsumerInfo info;
  if (!session::consumers().info_of(owner, info) || info.abi_minor < 23) {
    refused("show_picture", "a mod built for an ABI before 1.23, whose events cannot say how it went");
    return GRACEUI_REFUSED;
  }
  if (side != 0 && (side < grace::pictures::kShownSideMin || side > grace::pictures::kPictureSide)) {
    refused("show_picture", "a side that is not 0 or 16 to 512");
    return GRACEUI_REFUSED;
  }
  status = capture::show(consumer, info.id, key, side == 0 ? grace::pictures::kPictureSide : side, texture);
  if (status == GRACEUI_REFUSED) {
    refused("show_picture", "a key that is not valid");
  } else if (status == GRACEUI_FULL) {
    refused("show_picture", "every place for a picture is another mod's");
  }
  return status;
}

GraceUiStatus forget_pictures(GraceUiConsumer consumer, const char* prefix, std::uint64_t length) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted(consumer, status);
  if (owner == 0) {
    return status;
  }
  grace::abi::ConsumerInfo info;
  if (!session::consumers().info_of(owner, info) || (prefix == nullptr && length != 0) ||
      length > grace::pictures::kKeyMax) {
    refused("forget_pictures", "a prefix that is null with a length, or longer than a key");
    return GRACEUI_REFUSED;
  }
  status = capture::forget(consumer, owner, info.id,
                           std::string_view(prefix != nullptr ? prefix : "", static_cast<std::size_t>(length)));
  if (status == GRACEUI_REFUSED) {
    refused("forget_pictures", "a prefix of characters a key does not take");
  }
  return status;
}

GraceUiStatus show_panel(GraceUiConsumer consumer, std::uint64_t panel, bool visible) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_in_game(consumer, status);
  if (owner == 0) {
    return status;
  }
  if (is_window(consumer, panel)) {
    // A window opens with open_window (§5.1); hide_panel closes it, its mod told why (the mod).
    if (visible) {
      refused("show_panel", "a window, which opens with open_window");
      return GRACEUI_REFUSED;
    }
    desk::close(static_cast<std::uint16_t>(owner), panel);
    return GRACEUI_OK;
  }
  if (session::panels().set_visible(consumer, panel, visible) != grace::abi::PanelResult::ok) {
    refused(visible ? "show_panel" : "hide_panel", "a panel that is not the mod's");
    return GRACEUI_REFUSED;
  }
  // A hidden view holds no input (D77). Hidden above under the panels' lock, its holder read below: request_input
  // publishes the holder's panel and then asks under the same lock whether it is shown, so one of the two ends it.
  std::uint32_t generation = 0;
  std::uint64_t holding = 0;
  if (!visible && session::input_panel(generation, holding) && holding == panel) {
    input::close_holder(grace::input::Closed::released, generation);
  }
  return GRACEUI_OK;
}

GraceUiStatus submit(GraceUiConsumer consumer, std::uint64_t panel, const ListShape& shape, CopyList copy,
                     const void* context) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_in_game(consumer, status);
  if (owner == 0) {
    return status;
  }
  grace::abi::Panels& panels = session::panels();
  grace::abi::PanelDesc desc;
  std::uint32_t index = 0;
  if (panels.find(consumer, panel, desc, index) != grace::abi::PanelResult::ok) {
    refused("submit", "a panel that is not the mod's");
    return GRACEUI_REFUSED;
  }
  if (lists::has_list(index, panel)) {
    log_list_refusal(consumer, owner, "its panel has a list, which GraceUI draws (set_panel_list)");
    return GRACEUI_REFUSED;
  }
  grace::abi::Registry& registry = session::registry();
  registry.close_window(consumer);  // the mod's first submit ends its registration window (D76)
  registry.sweep();
  // The bounds, before anything is copied.
  if (!grace::abi::list_shape_fits(shape.vertex_count, shape.index_count, shape.command_count, shape.command_size)) {
    log_list_refusal(consumer, owner, grace::abi::refusal_name(grace::abi::Refusal::too_large));
    return GRACEUI_REFUSED;
  }
  if (!shape.arrays) {
    log_list_refusal(consumer, owner, "a null array for a count that is not 0");
    return GRACEUI_REFUSED;
  }
  grace::abi::DrawContext checks;
  checks.width = desc.width;
  checks.height = desc.height;
  std::uint64_t textures[grace::abi::kTexturesPerMod + 1];
  checks.texture_count = registry.owned(consumer, textures);
  if (const std::uint64_t shown = capture::shown_texture(consumer); shown != 0) {
    textures[checks.texture_count++] = shown;  // the kept picture it shows (ABI 1.23, D434)
  }
  checks.textures = textures;
  checks.atlas = grace::abi::kAtlasTexture;
  checks.atlas_generation = atlas::generation();

  grace::abi::DrawListBuffers& lists = panels.lists(index);
  const grace::abi::SpinGuard guard(lists.writer_lock());
  grace::abi::DrawListData& back = lists.back();
  try {
    back.vertices.resize(shape.vertex_count);
    back.indices.resize(shape.index_count);
    back.commands.resize(shape.command_count);
    copy(context, back);
  } catch (...) {
    fault("submit");
    return GRACEUI_FAULT;
  }
  back.atlas_generation = shape.atlas_generation;
  back.panel_generation = static_cast<std::uint32_t>(panel >> 8);
  back.placed_x = 0.0f;
  back.placed_y = 0.0f;
  back.beyond = 0.0f;  // a list GraceUI drew there before had its own (D544)
  const grace::abi::Refusal refusal = grace::abi::check_draw_list(back, checks);
  if (refusal != grace::abi::Refusal::none) {
    log_list_refusal(consumer, owner, grace::abi::refusal_name(refusal));
    return GRACEUI_REFUSED;  // the panel keeps its last list
  }
  if (!panels.alive(index, panel)) {
    return GRACEUI_REFUSED;  // its mod disconnected meanwhile, on another thread
  }
  lists.publish();
  state::lists_submitted.fetch_add(1, std::memory_order_relaxed);
  return GRACEUI_OK;
}

GraceUiStatus set_on_present(GraceUiConsumer consumer, std::uint64_t panel,
                             const grace::abi::PresentHookDesc& hook) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_in_game(consumer, status);
  if (owner == 0) {
    return status;
  }
  grace::abi::PanelDesc desc;
  std::uint32_t index = 0;
  if (session::panels().find(consumer, panel, desc, index) != grace::abi::PanelResult::ok) {
    refused("set_on_present", "a panel that is not the mod's");
    return GRACEUI_REFUSED;
  }
  std::uint64_t textures[grace::abi::kTexturesPerMod] = {};
  std::uint32_t texture_count = 0;
  if (hook.callback != nullptr) {
    if (lists::has_list(index, panel)) {
      refused("set_on_present", "a panel with a list, which GraceUI draws (set_panel_list)");
      return GRACEUI_REFUSED;
    }
    if (!grace::abi::valid_present_hook(hook)) {
      refused("set_on_present", "capacities outside 1 to a submission's bounds");
      return GRACEUI_REFUSED;
    }
    grace::abi::ConsumerInfo mod;
    if (session::consumers().info_of(owner, mod) && session::present_suspended(mod.id)) {
      refused("set_on_present", "the mod's callbacks were suspended this session");
      return GRACEUI_REFUSED;
    }
    // The textures the callback's lists may name: the mod's now. Its registration window closes once the callback is
    // set (below), as at a first submit (D76).
    texture_count = session::registry().owned(consumer, textures);
  }
  grace::abi::ConsumerInfo info;
  const std::string_view id = session::consumers().info_of(owner, info) ? std::string_view(info.id) : "a mod";
  grace::abi::PresentSet set = grace::abi::PresentSet::invalid;
  try {
    set = session::present().set(consumer, owner, panel, index, hook, textures, texture_count, id);
  } catch (...) {
    fault("set_on_present");  // no room for the hook's lists
    return GRACEUI_FAULT;
  }
  switch (set) {
    case grace::abi::PresentSet::ok: break;
    case grace::abi::PresentSet::full:
      refused("set_on_present", "the mod's callbacks or the session's are as many as GraceUI takes");
      return GRACEUI_FULL;
    case grace::abi::PresentSet::suspended:
      refused("set_on_present", "the mod's callbacks were suspended this session");
      return GRACEUI_REFUSED;
    default:
      refused("set_on_present", "GraceUI's own check of the panel's slot or the mod's number");
      return GRACEUI_REFUSED;
  }
  if (session::consumers().owner_of(consumer) != owner) {
    // Its mod disconnected on another thread meanwhile, after forget() took its hooks out: this one goes too.
    session::present().remove_owner(consumer, 0);
    return GRACEUI_NOT_CONNECTED;
  }
  if (hook.callback != nullptr) {
    grace::abi::Registry& registry = session::registry();
    registry.close_window(consumer);
    registry.sweep();
  }
  return GRACEUI_OK;
}

bool in_present_callback() noexcept { return draw::in_present_callback(); }

namespace {
constinit std::atomic<bool> g_callback_call_logged{false};
}  // namespace

GraceUiStatus refused_in_callback(const char* slot) noexcept {
  if (!g_callback_call_logged.exchange(true, std::memory_order_relaxed)) {
    log_line("%s was called from inside an on_present callback: refused (logged once)", slot);
  }
  return GRACEUI_REFUSED;
}

GraceUiStatus request_input(GraceUiConsumer consumer, std::uint32_t kind, std::uint32_t wants, std::uint64_t panel,
                            std::uint32_t flags, GraceUiInputAnswer& out, bool start_sized, float pointer_x,
                            float pointer_y) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_in_game(consumer, status);
  if (owner == 0) {
    return status;
  }
  grace::abi::Panels& panels = session::panels();
  grace::abi::PanelDesc desc;
  std::uint32_t index = 0;
  const bool modal = kind == GRACEUI_HOLDER_MODAL;
  // The pointer's start (ABI 1.19, D374) only from a request of 1.19's size, with the mouse, within the panel.
  // The camera's turning (ABI 1.30, D540) only from a mod built for it, whose poll knows its event.
  grace::abi::ConsumerInfo info;
  const bool looks = session::consumers().info_of(owner, info) && info.abi_minor >= 30;
  const std::uint32_t known = GRACEUI_INPUT_EVENTS | (start_sized ? std::uint32_t{GRACEUI_INPUT_POINTER_AT} : 0u) |
                              (looks ? std::uint32_t{GRACEUI_INPUT_LOOK} : 0u);
  const bool start = (flags & GRACEUI_INPUT_POINTER_AT) != 0;
  const bool look = (flags & GRACEUI_INPUT_LOOK) != 0;
  if ((kind != GRACEUI_HOLDER_PANEL && !modal) || wants == 0 || (wants & ~std::uint32_t{7}) != 0 ||
      (flags & ~known) != 0 || ((start || look) && (wants & GRACEUI_WANT_MOUSE) == 0) ||
      panels.find(consumer, panel, desc, index) != grace::abi::PanelResult::ok ||
      (desc.flags & GRACEUI_PANEL_TAKES_INPUT) == 0 || modal != (desc.layer == GRACEUI_LAYER_MODAL) ||
      (desc.flags & grace::abi::kPanelWindow) != 0 || (start && !grace::abi::within(desc, pointer_x, pointer_y))) {
    refused("request_input", "a request that names no panel of the mod's that may take input (a window takes it with "
                             "open_window), or a kind, wants, flags or pointer's start that do not suit it");
    return GRACEUI_REFUSED;
  }
  // Under the panels' lock, on the mod's thread: view() is the present thread's, which never waits and misses a panel
  // that another of the mod's threads is moving at that moment (D350, D352).
  if (!panels.shown(consumer, panel)) {
    out.answer = GRACEUI_INPUT_NOT_NOW;
    out.why = GRACEUI_NOT_NOW_NOT_READY;  // a hidden view cannot be shown holding input
    return GRACEUI_OK;
  }
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  input::buffer_size(width, height);
  const bool stands = standing::stands(index, panel);
  if (stands && !standing::can_be_seen(index, panel, desc.width, desc.height, static_cast<float>(width),
                                       static_cast<float>(height), wants != GRACEUI_WANT_MOUSE)) {
    out.answer = GRACEUI_INPUT_NOT_NOW;
    out.why = GRACEUI_NOT_NOW_NOT_READY;  // nor one that stands where the camera can't see it (D519)
    return GRACEUI_OK;
  }
  input::PointerStart at;
  if (start) {
    const grace::abi::Rect rect = grace::abi::place(desc, static_cast<float>(width), static_cast<float>(height));
    at.x = rect.x0 + pointer_x;
    at.y = rect.y0 + pointer_y;
    if (stands && !standing::to_display(index, panel, pointer_x, pointer_y, at.x, at.y)) {
      at.x = static_cast<float>(width) / 2.0f;  // not drawn yet: from the middle
      at.y = static_cast<float>(height) / 2.0f;
    }
  }
  const grace::input::Request answer =
      input::request(static_cast<std::uint16_t>(owner), modal ? grace::input::Kind::modal : grace::input::Kind::panel,
                     static_cast<std::uint8_t>(wants), start ? &at : nullptr);
  out.answer = static_cast<std::uint32_t>(answer.answer);
  switch (answer.answer) {
    case grace::input::Answer::granted: {
      // Asked again by the mod that holds it, for another of its panels: what this request names goes with it. For the
      // same panel its wants stay as they are, set_input_wants' to change (D550).
      const std::uint64_t before = session::panel_of_holder(answer.holder.generation);
      session::set_input_panel(answer.holder.generation, panel);
      if (before != 0 && before != panel && info.abi_minor >= 31) {
        if (answer.holder.wants != wants) {
          input::set_wants(static_cast<std::uint16_t>(owner), static_cast<std::uint8_t>(wants));
        }
        input::forget_pointer_shape();  // a text field's beam is nothing to the panel it goes to
      }
      input::let_look(answer.holder.generation, look);
      try {
        lists::superseded(answer.holder.generation);
        if (lists::has_list(index, panel)) {
          // GraceUI takes them for the list it draws there, and tells the mod what was chosen (D520).
          lists::granted(consumer, owner, index, panel, answer.holder.generation, (flags & GRACEUI_INPUT_EVENTS) != 0);
        } else if (lists::let_go(answer.holder.generation) || (flags & GRACEUI_INPUT_EVENTS) != 0) {
          // Its holder's events go to it from now (D176), or again, once its list held them (D520); a request that ends
          // at once below ends them too.
          input::holder_mail()->enable(static_cast<std::uint16_t>(owner), consumer, answer.holder.generation);
          input::holder_mail_enabled(answer.holder.generation);
        }
      } catch (...) {
        input::close_holder(grace::input::Closed::fault, answer.holder.generation);
        fault("request_input");
        return GRACEUI_FAULT;
      }
      // The panel may have been hidden or removed (its mod's other thread, or its disconnect) between the check above
      // and the grant, and that thread then found no holder of it to end: asked again here, under the panels' lock.
      if (!panels.shown(consumer, panel)) {
        input::close_holder(grace::input::Closed::released, answer.holder.generation);
        out.answer = GRACEUI_INPUT_NOT_NOW;
        out.why = GRACEUI_NOT_NOW_NOT_READY;
      }
      hooks::wake();  // the list beside it has the pointer from now (D549), or its own the mouse alone (D550)
      break;
    }
    case grace::input::Answer::refused: {
      out.holder_kind = static_cast<std::uint32_t>(answer.holder.kind);
      char id[GRACEUI_ID_MAX + 1];
      if (answer.holder.kind == grace::input::Kind::menu) {
        std::memcpy(id, "graceui", 8);
      } else {
        id_of(answer.holder.owner, id);
      }
      std::memcpy(out.holder, id, sizeof id < sizeof out.holder ? sizeof id : sizeof out.holder);
      out.holder[sizeof out.holder - 1] = '\0';
      break;
    }
    case grace::input::Answer::not_now:
      out.why = static_cast<std::uint32_t>(answer.why) <= GRACEUI_NOT_NOW_GAME_MENU
                    ? static_cast<std::uint32_t>(answer.why)
                    : GRACEUI_NOT_NOW_NOT_READY;
      break;
  }
  return GRACEUI_OK;
}

GraceUiStatus release_input(GraceUiConsumer consumer) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_in_game(consumer, status);
  if (owner == 0) {
    return status;
  }
  input::release(static_cast<std::uint16_t>(owner));  // nothing if it does not hold input
  return GRACEUI_OK;
}

GraceUiStatus set_input_wants(GraceUiConsumer consumer, std::uint32_t wants) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_in_game(consumer, status);
  if (owner == 0) {
    return status;
  }
  if (wants == 0 || (wants & ~std::uint32_t{7}) != 0) {
    refused("set_input_wants", "wants that are 0 or name a device GraceUI does not know");
    return GRACEUI_REFUSED;
  }
  // The menu's holder and GraceUI's desktop are never a mod's: only a holder of request_input's has this owner.
  input::set_wants(static_cast<std::uint16_t>(owner), static_cast<std::uint8_t>(wants));
  hooks::wake();  // a list's pad is looked at from now, or no longer (D520)
  return GRACEUI_OK;  // nothing done if it holds nothing: its holder's end is in its events
}

GraceUiStatus set_pointer_shape(GraceUiConsumer consumer, std::uint32_t shape) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_in_game(consumer, status);
  if (owner == 0) {
    return status;
  }
  if (shape > GRACEUI_POINTER_RESIZE_NESW) {
    refused("set_pointer_shape", "a shape GraceUI does not draw");
    return GRACEUI_REFUSED;
  }
  input::set_pointer_shape(static_cast<std::uint16_t>(owner), shape);  // ignored but for its holder of the mouse
  return GRACEUI_OK;
}

GraceUiStatus set_caret(GraceUiConsumer consumer, std::uint64_t panel, float x, float y, float height) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_in_game(consumer, status);
  if (owner == 0) {
    return status;
  }
  grace::abi::PanelDesc desc;
  std::uint32_t index = 0;
  const bool finite = std::isfinite(x) && std::isfinite(y) && std::isfinite(height) && height >= 0.0f &&
                      std::fabs(x) < 1.0e6f && std::fabs(y) < 1.0e6f && height < 1.0e6f;
  if (!finite || session::panels().find(consumer, panel, desc, index) != grace::abi::PanelResult::ok) {
    refused("set_caret", "a caret that is not finite, or a panel not the mod's");
    return GRACEUI_REFUSED;
  }
  // Only the caret of what has the keyboard counts: the holder's, or the focused window's mod's while the desktop holds
  // input (D378). A mod's field has none otherwise.
  const std::uint32_t focused = desk::focused_owner();
  if (focused != 0 ? focused != owner : input::capture().holder().owner != owner) {
    return GRACEUI_OK;
  }
  if (height <= 0.0f) {
    input::set_mod_caret(static_cast<std::uint16_t>(owner), 0, 0, 0);
    return GRACEUI_OK;
  }
  std::uint32_t width = 0;
  std::uint32_t buffer_height = 0;
  input::buffer_size(width, buffer_height);
  const grace::abi::Rect rect = grace::abi::place(desc, static_cast<float>(width), static_cast<float>(buffer_height));
  float at_x = rect.x0 + x;
  float at_y = rect.y0 + y;
  if (standing::stands(index, panel) && !standing::to_display(index, panel, x, y, at_x, at_y)) {
    input::set_mod_caret(static_cast<std::uint16_t>(owner), 0, 0, 0);  // nowhere to be seen (D519)
    return GRACEUI_OK;
  }
  input::set_mod_caret(static_cast<std::uint16_t>(owner), static_cast<std::int32_t>(std::lround(at_x)),
                       static_cast<std::int32_t>(std::lround(at_y)), static_cast<std::int32_t>(std::lround(height)));
  return GRACEUI_OK;
}

GraceUiStatus pad_keyboard(GraceUiConsumer consumer, bool open, std::uint32_t mode, std::uint64_t panel, float x,
                           float y, float width, float height) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_in_game(consumer, status);
  if (owner == 0) {
    return status;
  }
  if (!open) {
    steam::dismiss_owner(owner);  // none open for it: nothing to close
    return GRACEUI_OK;
  }
  grace::abi::PanelDesc desc;
  std::uint32_t index = 0;
  const auto fits = [](float v) { return std::isfinite(v) && std::fabs(v) < 1.0e6f; };
  if (mode > GRACEUI_PAD_KEYBOARD_NUMERIC || !fits(x) || !fits(y) || !fits(width) || !fits(height) || width < 1.0f ||
      height < 1.0f || session::panels().find(consumer, panel, desc, index) != grace::abi::PanelResult::ok) {
    refused("pad_keyboard", "a mode, a field or a panel that is not the mod's");
    return GRACEUI_REFUSED;
  }
  const grace::input::Holder holder = input::capture().holder();
  if (holder.phase != grace::input::Phase::active || holder.owner != owner || holder.kind == grace::input::Kind::menu ||
      !holder.takes(grace::input::want_keyboard)) {
    // Steam's keyboard types as keys do: a holder that does not take the keyboard would let them reach the game.
    refused("pad_keyboard", "the mod does not hold input with the keyboard");
    return GRACEUI_REFUSED;
  }
  std::uint32_t buffer_width = 0;
  std::uint32_t buffer_height = 0;
  input::buffer_size(buffer_width, buffer_height);
  const grace::abi::Rect rect =
      grace::abi::place(desc, static_cast<float>(buffer_width), static_cast<float>(buffer_height));
  float at_x = rect.x0 + x;
  float at_y = rect.y0 + y;
  if (standing::stands(index, panel)) {
    standing::to_display(index, panel, x, y, at_x, at_y);  // beside the field as it stands (D519)
  }
  auto left = static_cast<std::int32_t>(std::lround(at_x));
  auto top = static_cast<std::int32_t>(std::lround(at_y));
  auto w = static_cast<std::int32_t>(std::lround(width));
  auto h = static_cast<std::int32_t>(std::lround(height));
  input::buffer_to_client(left, top, w, h);
  switch (steam::show_keyboard(owner, holder.generation, static_cast<steam::KeyboardMode>(mode), left, top, w, h)) {
    case steam::Outcome::shown:
      return GRACEUI_OK;
    case steam::Outcome::unavailable:
      return GRACEUI_UNAVAILABLE;
    case steam::Outcome::gone:
      break;
  }
  refused("pad_keyboard", "the mod's holder ended during the call");
  return GRACEUI_REFUSED;
}

GraceUiStatus browser_view(GraceUiConsumer consumer, GraceUiBrowserView& out) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  if (admitted(consumer, status) == 0) {
    return status;
  }
  spaces::browser_view(out);
  return GRACEUI_OK;
}

GraceUiStatus stop_serving(GraceUiConsumer consumer) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  if (admitted(consumer, status) == 0) {
    return status;
  }
  status = spaces::stop();
  if (status == GRACEUI_REFUSED) {
    refused("stop_serving", "the game's GraceUI serves every mod's pages: only a process that called "
                            "GraceUI_ServeOnly ends it");
  } else if (status == GRACEUI_FAULT) {
    log_line("stop_serving: GraceUI did not end in 5 s");
  }
  return status;
}

GraceUiStatus set_world_state(GraceUiConsumer consumer, std::uint32_t flags) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  if (admitted(consumer, status) == 0) {
    return status;
  }
  std::uint32_t combined = 0;
  if (!session::world().set(consumer, flags, combined)) {
    refused("set_world_state", "a flag GraceUI does not know");
    return GRACEUI_REFUSED;
  }
  apply_world(combined);
  return GRACEUI_OK;
}

namespace {

// A virtual key's place on the keyboard, as DirectInput and the window's messages name it (grace::input::Key): kNoKey
// for 0, and for a virtual key that is a mouse button or has no scan code on this keyboard layout.
grace::input::Key key_of_virtual(std::uint32_t vk) noexcept {
  switch (vk) {
    case 0: return grace::input::kNoKey;
    case VK_LBUTTON: case VK_RBUTTON: case VK_MBUTTON: case VK_XBUTTON1: case VK_XBUTTON2: case VK_CANCEL:
      return grace::input::kNoKey;
    default: break;
  }
  if (const grace::input::Key fixed = grace::input::fixed_key_of_virtual(vk); fixed != grace::input::kNoKey) {
    return fixed;  // an arrow, not the numpad's key that shares its scan code (D530)
  }
  if (vk > 0xFE) {
    return grace::input::kNoKey;
  }
  const UINT scan = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC_EX);
  if ((scan & 0x7Fu) == 0) {
    return grace::input::kNoKey;
  }
  const bool extended = (scan & 0xFF00u) == 0xE000u || (scan & 0xFF00u) == 0xE100u;
  return static_cast<grace::input::Key>((scan & 0x7Fu) | (extended ? 0x80u : 0u));
}

// The other way, for describe_hotkey (D210): a DirectInput code's virtual key, or 0.
std::uint32_t virtual_of_key(grace::input::Key key) noexcept {
  if (key == grace::input::kNoKey) {
    return 0;
  }
  if (const std::uint32_t fixed = grace::input::virtual_of_fixed_key(key); fixed != 0) {
    return fixed;
  }
  const UINT scan = (key & 0x80u) != 0 ? (0xE000u | (key & 0x7Fu)) : key;
  return MapVirtualKeyW(scan, MAPVK_VSC_TO_VK_EX);
}

// An action's id within its mod: 1 to 32 of a-z, 0-9 and '-'.
bool valid_action(std::string_view action) noexcept {
  if (action.empty() || action.size() > grace::input::kActionMax) {
    return false;
  }
  for (const char c : action) {
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) {
      return false;
    }
  }
  return true;
}

}  // namespace

GraceUiStatus wake_event(GraceUiConsumer consumer, void*& event) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted(consumer, status);
  if (owner == 0) {
    return status;
  }
  if (!wake::handle_for(owner, event)) {
    log_line("a wait handle could not be made");
    return GRACEUI_FAULT;
  }
  return GRACEUI_OK;
}

GraceUiStatus describe_hotkey(GraceUiConsumer consumer, std::uint32_t id, GraceUiHotkeyBinding& out) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_in_game(consumer, status);
  if (owner == 0) {
    return status;
  }
  try {
    grace::input::Listed one;
    if (!input::hotkeys().find(id, one) || one.owner != owner) {
      refused("describe_hotkey", "a hotkey id that is not the mod's");
      return GRACEUI_REFUSED;
    }
    out.bound = (one.key_bound ? GRACEUI_HOTKEY_KEY_BOUND : 0u) | (one.chord_bound ? GRACEUI_HOTKEY_CHORD_BOUND : 0u);
    out.key = virtual_of_key(one.key);
    out.modifiers = one.key == grace::input::kNoKey ? 0u : one.modifiers;
    out.pad_chord = one.chord;
    out.reserved = 0;
    const std::string key = one.key == grace::input::kNoKey ? std::string() : grace::input::key_text(one.key, one.modifiers);
    const std::string chord = one.chord == 0 ? std::string() : grace::input::chord_text(one.chord);
    std::memset(out.key_text, 0, sizeof out.key_text);
    std::memset(out.chord_text, 0, sizeof out.chord_text);
    std::memcpy(out.key_text, key.data(), std::min(key.size(), sizeof out.key_text - 1));
    std::memcpy(out.chord_text, chord.data(), std::min(chord.size(), sizeof out.chord_text - 1));
    return GRACEUI_OK;
  } catch (...) {
    fault("describe_hotkey");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus set_hotkey_enabled(GraceUiConsumer consumer, std::uint32_t id, bool enabled) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_in_game(consumer, status);
  if (owner == 0) {
    return status;
  }
  if (!input::hotkeys().set_enabled(static_cast<std::uint16_t>(owner), id, enabled)) {
    refused("set_hotkey_enabled", "a hotkey id that is not the mod's");
    return GRACEUI_REFUSED;
  }
  hooks::wake();  // the Hotkeys page says it is paused, or no longer (D280)
  return GRACEUI_OK;
}

GraceUiStatus register_hotkey(GraceUiConsumer consumer, std::uint32_t key, std::uint32_t modifiers,
                              std::uint32_t pad_chord, std::string_view action, std::string_view name,
                              std::string_view opens, std::uint32_t& id) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_in_game(consumer, status);
  if (owner == 0) {
    return status;
  }
  if (pad_chord != 0) {
    // A mod built before ABI 1.3 meant nothing by the field's halves, and was answered not_yet: it still is (D204).
    grace::abi::ConsumerInfo info;
    if (!session::consumers().info_of(owner, info) || info.abi_minor < 3) {
      return GRACEUI_NOT_YET;
    }
  }
  // A page key (ABI 1.13, D306): a page id of the mod's own space, on the keyboard only for now.
  if (!opens.empty() && (!grace::protocol::valid_id(opens) || pad_chord != 0)) {
    refused("register_hotkey", "a page key whose page is not a page id, or with a pad chord (a page key is the "
                               "keyboard's for now)");
    return GRACEUI_REFUSED;
  }
  const grace::input::Key place = key_of_virtual(key);
  if (!valid_action(action) || !grace::abi::valid_name(name) || (key != 0 && place == grace::input::kNoKey) ||
      modifiers > 0xFFu) {
    refused("register_hotkey", "an action that is not an id, a name that is not a display name, or a key with no "
                               "place on the keyboard");
    return GRACEUI_REFUSED;
  }
  std::uint32_t added_id = 0;
  grace::input::Binding binding;
  // The player's binding of this action, kept from an earlier change, over the mod's defaults (G37, D208).
  grace::input::Chosen chosen;
  grace::abi::ConsumerInfo mod;
  const bool kept = session::consumers().info_of(owner, mod) &&
                    input::kept_bindings().find(std::string_view(mod.id), action, chosen);
  const grace::input::Added added = input::hotkeys().add(static_cast<std::uint16_t>(owner), action, place,
                                                         static_cast<std::uint8_t>(modifiers), pad_chord,
                                                         input::menu_key(), added_id, &binding, name,
                                                         kept ? &chosen : nullptr);
  switch (added) {
    case grace::input::Added::bound:
      break;
    case grace::input::Added::unbound:
      if (!kept && ((key != 0 && !binding.key) || (pad_chord != 0 && !binding.chord))) {
        char mod_id[GRACEUI_ID_MAX + 1];
        id_of(owner, mod_id);
        const char* what = key != 0 && !binding.key && pad_chord != 0 && !binding.chord ? "its default key and chord are"
                           : key != 0 && !binding.key                                    ? "its default key is"
                                                                                         : "its default chord is";
        log_line("%s's hotkey %.*s is unbound: %s taken", mod_id, static_cast<int>(action.size()), action.data(), what);
      }
      break;
    case grace::input::Added::invalid:
      refused("register_hotkey", "a reserved key (Escape, a modifier, Alt+F4), an unknown modifier, a pad chord that "
                                 "is not two different buttons, or an action the mod has already");
      return GRACEUI_REFUSED;
    case grace::input::Added::full:
      return GRACEUI_FULL;
  }
  if (session::consumers().owner_of(consumer) != owner) {
    // The mod disconnected meanwhile, on another thread, and its clean-up may have run before the hotkey was added.
    input::hotkeys().remove(added_id);
    return GRACEUI_NOT_CONNECTED;
  }
  if (!opens.empty()) {
    // Unarmed until GraceUI's thread finds its page among the space's (D306): meanwhile its key is the game's.
    input::hotkeys().set_page(static_cast<std::uint16_t>(owner), added_id);
    try {
      input::add_page_key(added_id, std::string_view(mod.id), opens);
    } catch (...) {
      input::hotkeys().remove(added_id);
      return GRACEUI_FAULT;
    }
  }
  id = added_id;
  hooks::wake();  // the Hotkeys page lists it (D206); a page key is armed once its page is there
  return added == grace::input::Added::unbound ? GRACEUI_UNBOUND : GRACEUI_OK;  // D164: the mod learns which
}

namespace {

// A mod's number for a slot of ABI 1.29's taps, or 0 with the status.
std::uint32_t admitted_to_tap(GraceUiConsumer consumer, const char* slot, GraceUiStatus& status) noexcept {
  const std::uint32_t owner = admitted_in_game(consumer, status);
  grace::abi::ConsumerInfo info;
  if (owner != 0 && (!session::consumers().info_of(owner, info) || info.abi_minor < 29)) {
    refused(slot, "a mod built before ABI 1.29");
    status = GRACEUI_REFUSED;
    return 0;
  }
  return owner;
}

}  // namespace

GraceUiStatus tap_list(GraceUiConsumer consumer, std::uint32_t action, std::uint32_t key, std::uint32_t where,
                       GraceUiTapAnswer& out) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_to_tap(consumer, "tap_list", status);
  if (owner == 0) {
    return status;
  }
  const grace::input::Key place = key_of_virtual(key);
  grace::abi::ConsumerInfo info;
  const bool goods = where == GRACEUI_TAP_ON_GOODS && session::consumers().info_of(owner, info) && info.abi_minor >= 33;
  const bool known = goods ? action >= GRACEUI_TAP_UP && action <= GRACEUI_TAP_NEXT_KIND && action != GRACEUI_TAP_TALK
                           : where == GRACEUI_TAP_ON_LIST && action >= GRACEUI_TAP_UP && action <= GRACEUI_TAP_TALK;
  if (!known || !grace::input::tap_key(place) || place == input::menu_key()) {
    refused("tap_list", "an action that is not up, down, choose or talk (left, right, back and the kinds on a page of "
                        "goods alone, and no talk there), or a key it may not be");
    return GRACEUI_REFUSED;
  }
  std::uint32_t serial = 0;
  out.answer =
      static_cast<std::uint32_t>(taps::ask(owner, static_cast<grace::input::Tap>(action), place, goods, serial));
  out.ticket = out.answer == GRACEUI_TAP_TAKEN ? serial : 0u;
  return GRACEUI_OK;
}

GraceUiStatus hold_back_player(GraceUiConsumer consumer, GraceUiTapAnswer& out) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted_to_tap(consumer, "hold_back_player", status);
  if (owner == 0) {
    return status;
  }
  out.answer = static_cast<std::uint32_t>(taps::hold_back(owner));
  out.ticket = 0;
  return GRACEUI_OK;
}

void display_at_connect(GraceUiConnectAnswer& out) noexcept {
  const display::Snapshot now = display::read();
  out.ui_scale = now.ui_scale;
  out.ui_scale_default = now.ui_scale_default;
  out.display_width = now.width;
  out.display_height = now.height;
  out.plain_text = now.plain_text ? 1u : 0u;  // ABI 1.9 (D268)
}

static_assert(grace::input::kByKey == GRACEUI_HOTKEY_BY_KEY && grace::input::kByChord == GRACEUI_HOTKEY_BY_CHORD,
              "grace-input says what pressed a hotkey in ABI 1.7's own bits (D243)");

GraceUiStatus poll(GraceUiConsumer consumer, GraceUiEvent& out, bool protocol, bool holder, bool display_ok,
                   bool files, bool windows, bool pictures, bool shown, bool lists) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted(consumer, status);
  if (owner == 0) {
    return status;
  }
  try {
    grace::input::Mail mail;
    std::uint32_t dropped = 0;
    // A list's events wait in a queue of their own: of two holders, the one that held first is told first (D534).
    const grace::input::Before listed = lists ? lists::waiting_of(consumer, owner) : grace::input::Before{};
    while (holder && input::holder_mail()->take(static_cast<std::uint16_t>(owner), consumer, mail, dropped, listed)) {
      if (mail.panel != 0 && !windows) {
        continue;  // a window's event, for an event too small to carry it (ABI 1.16): never given
      }
      fill_holder_event(consumer, mail, dropped, out);
      return GRACEUI_OK;
    }
    // What was chosen in a list of its own, and that list's holder's end (ABI 1.27, D520).
    if (GraceUiStatus said = GRACEUI_OK; lists && lists::take(consumer, owner, out, said)) {
      return said;
    }
    // The display, once a revision (D180): after warm-up, and after each change of its size or ui.scale.
    if (display::Snapshot now; display_ok && display::take(owner, now)) {
      out.kind = GRACEUI_EVENT_DISPLAY;
      out.display_width = now.width;
      out.display_height = now.height;
      out.ui_scale = now.ui_scale;
      out.ui_scale_default = now.ui_scale_default;
      out.scale = now.scale;
      out.content_scale = now.content_scale;
      out.faces_scale = session::registry().scaled_faces_of(consumer) ? now.faces_scale : 0.0f;
      out.plain_text = now.plain_text ? 1u : 0u;  // ABI 1.9 (D268): written only as far as the mod's event reaches
      return GRACEUI_OK;
    }
  } catch (...) {
    fault("poll");
    return GRACEUI_FAULT;
  }
  grace::input::Press press;
  if (input::hotkeys().take(static_cast<std::uint16_t>(owner), press)) {
    out.kind = GRACEUI_EVENT_HOTKEY;
    out.hotkey_id = press.id;
    out.count = press.count;
    out.hotkey_by = press.by;  // ABI 1.7 (D243): written to an event of 1.2's size or more, as the display's fields
    return GRACEUI_OK;
  }
  // A capture's end (ABI 1.17, D369), to an event that holds it.
  if (capture::Result ended; pictures && capture::take(consumer, owner, ended)) {
    out.kind = GRACEUI_EVENT_CAPTURED;
    out.ticket = ended.ticket;
    out.capture_status = ended.status;
    out.picture_width = ended.width;
    out.picture_height = ended.height;
    out.picture_bytes = ended.bytes;  // ABI 1.18 (D373): written only as far as the mod's event reaches
    return GRACEUI_OK;
  }
  // How its show_picture went (ABI 1.23, D434), to an event that holds it.
  if (grace::pictures::ShownEvent picture; shown && capture::take_shown(consumer, picture)) {
    out.kind = GRACEUI_EVENT_PICTURE;
    out.picture_status = static_cast<std::uint32_t>(picture.how);
    out.picture_width = picture.width;
    out.picture_height = picture.height;
    return GRACEUI_OK;
  }
  // How its newest tap for the game's list ended (ABI 1.29, D530): to a mod built for it, whose event holds the word.
  if (grace::abi::ConsumerInfo info; lists && session::consumers().info_of(owner, info) && info.abi_minor >= 29) {
    if (grace::input::EndedTap tap; taps::take(owner, tap)) {
      out.kind = GRACEUI_EVENT_TAP;
      out.ticket = tap.serial;
      out.tap_end = static_cast<std::uint32_t>(tap.end);
      return GRACEUI_OK;
    }
  }
  // The player changed one of its hotkeys (D210): to a mod built for ABI 1.4 or later, which knows the kind.
  if (grace::abi::ConsumerInfo info; session::consumers().info_of(owner, info) && info.abi_minor >= 4) {
    // One was let go (ABI 1.27, D521), its press taken above.
    std::uint32_t let_go = 0;
    if (info.abi_minor >= 27 && input::hotkeys().take_release(static_cast<std::uint16_t>(owner), let_go)) {
      out.kind = GRACEUI_EVENT_HOTKEY_RELEASED;
      out.hotkey_id = let_go;
      out.count = 0;
      return GRACEUI_OK;
    }
    std::uint32_t changed = 0;
    if (input::hotkeys().take_changed(static_cast<std::uint16_t>(owner), changed)) {
      out.kind = GRACEUI_EVENT_HOTKEY_CHANGED;
      out.hotkey_id = changed;
      out.count = 0;
      return GRACEUI_OK;
    }
  }
  out.kind = GRACEUI_EVENT_NONE;
  if (!protocol) {
    return GRACEUI_OK;  // a 0.1 mod's event: hotkeys alone
  }
  try {
    grace::spaces::EventKind kind = grace::spaces::EventKind::none;
    std::uint64_t reply = 0;
    std::uint64_t length = 0;
    grace::spaces::FileOut file;
    file.buffer = out.file;
    file.capacity = out.file_capacity;
    file.takes = files;
    const grace::spaces::Status polled =
        spaces::registry().poll(consumer, out.frame, out.frame_capacity, kind, reply, length, file);
    out.kind = static_cast<std::uint32_t>(kind);
    out.reply = reply;
    out.frame_length = length;
    out.file_length = file.length;
    return polled == grace::spaces::Status::full ? GRACEUI_FULL : GRACEUI_OK;
  } catch (...) {
    fault("poll");
    return GRACEUI_FAULT;
  }
}

namespace {

GraceUiStatus status_of(grace::spaces::Status status) noexcept {
  switch (status) {
    case grace::spaces::Status::ok: return GRACEUI_OK;
    case grace::spaces::Status::duplicate: return GRACEUI_DUPLICATE_ID;
    case grace::spaces::Status::full: return GRACEUI_FULL;
    case grace::spaces::Status::not_yet: return GRACEUI_NOT_YET;  // publish before register_pages (D286)
    case grace::spaces::Status::refused:
    case grace::spaces::Status::too_new: break;
  }
  return GRACEUI_REFUSED;
}

}  // namespace

GraceUiStatus register_pages(GraceUiConsumer consumer, std::uint32_t views, std::uint32_t version,
                             std::string_view pages, std::string_view settings, std::string_view increment) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  const std::uint32_t owner = admitted(consumer, status);
  if (owner == 0) {
    return status;
  }
  if (session::notice_only()) {
    return GRACEUI_INACTIVE;  // no server beside an anti-cheat (D81), and no menu
  }
  try {
    char mod_id[GRACEUI_ID_MAX + 1];
    id_of(owner, mod_id);
    grace::spaces::Registration registration;
    registration.views = views;
    registration.version = std::to_string(GRACEUI_VERSION_MAJOR(version)) + "." +
                           std::to_string(GRACEUI_VERSION_MINOR(version)) + "." +
                           std::to_string(GRACEUI_VERSION_PATCH(version));
    registration.increment = std::string(increment);
    registration.pages = pages;
    registration.settings = settings;
    grace::abi::ConsumerInfo info;
    const bool known = session::consumers().info_of(owner, info);
    registration.takes_files = known && info.abi_minor >= 6;    // D226
    registration.takes_tiles = known && info.abi_minor >= 12;   // D298
    std::string why;
    const grace::spaces::Status added = spaces::registry().add(consumer, mod_id, registration, why);
    if (added != grace::spaces::Status::ok) {
      log_line("%s's register_pages refused: %s", mod_id, why.c_str());
      if (added == grace::spaces::Status::too_new) {
        // Once a mod, in words the player can act on (D264): the mod wants a newer GraceUI than this one. Keyed by the
        // mod's number, so that a mod that asks again replaces its notice rather than adding one.
        session::own_notice(0x4E000000u | owner, GRACEUI_TONE_WARNING, "%s needs a newer GraceUI for its pages: %s.",
                            info.name[0] != '\0' ? info.name : mod_id, why.c_str());
      }
      return status_of(added);
    }
    if (session::consumers().owner_of(consumer) != owner) {
      spaces::registry().remove_owner(consumer);  // the mod disconnected meanwhile, on another thread
      return GRACEUI_NOT_CONNECTED;
    }
    log_line("%s registered its space (%s%s)", mod_id, (views & GRACEUI_VIEW_GAME) != 0 ? "the game's menu" : "",
             (views & GRACEUI_VIEW_BROWSER) != 0 ? ((views & GRACEUI_VIEW_GAME) != 0 ? " and the browser" : "the browser")
                                                 : "");
    hooks::wake();  // GraceUI's own thread starts the browser view's server, if it is wanted now
    return GRACEUI_OK;
  } catch (...) {
    fault("register_pages");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus publish(GraceUiConsumer consumer, std::string_view frame) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  if (admitted(consumer, status) == 0) {
    return status;
  }
  try {
    std::string why;
    const grace::spaces::Status published = spaces::registry().publish(consumer, frame, why);
    return status_of(published);  // a refused one is logged by the registry, with why (D512)
  } catch (...) {
    fault("publish");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus answer(GraceUiConsumer consumer, std::uint64_t reply, std::string_view frame) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  if (admitted(consumer, status) == 0) {
    return status;
  }
  try {
    std::string why;
    const grace::spaces::Status answered = spaces::registry().answer(consumer, reply, frame, why);
    return status_of(answered);
  } catch (...) {
    fault("answer");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus answer_file(GraceUiConsumer consumer, std::uint64_t reply, std::string_view frame, std::string_view name,
                          std::span<const std::uint8_t> bytes) noexcept {
  GraceUiStatus status = GRACEUI_OK;
  if (admitted(consumer, status) == 0) {
    return status;
  }
  try {
    std::string why;
    const grace::spaces::GivenFile file{name, bytes};
    const grace::spaces::Status answered = spaces::registry().answer(consumer, reply, frame, why, &file);
    return status_of(answered);
  } catch (...) {
    fault("answer_file");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus answer_tile(GraceUiConsumer consumer, std::uint64_t reply, std::uint32_t status,
                          std::span<const std::uint8_t> bytes) noexcept {
  GraceUiStatus admitted_status = GRACEUI_OK;
  if (admitted(consumer, admitted_status) == 0) {
    return admitted_status;
  }
  grace::serve::TileStatus as;
  switch (status) {
    case GRACEUI_TILE_BYTES: as = grace::serve::TileStatus::bytes; break;
    case GRACEUI_TILE_NONE: as = grace::serve::TileStatus::none; break;
    case GRACEUI_TILE_STALE: as = grace::serve::TileStatus::stale; break;
    default:
      refused("answer_tile", "a status that is not GRACEUI_TILE_BYTES, _NONE or _STALE");
      return GRACEUI_REFUSED;
  }
  try {
    switch (spaces::registry().answer_tile(consumer, reply, as, bytes)) {
      case grace::spaces::Registry::TileAnswered::ok:
        return GRACEUI_OK;
      case grace::spaces::Registry::TileAnswered::too_late:
        return GRACEUI_TOO_LATE;  // the view had none for now (D298)
      case grace::spaces::Registry::TileAnswered::refused:
        break;
    }
    refused("answer_tile", "a reply that waits for no tile, or bytes not of the request's kind's length");
    return GRACEUI_REFUSED;
  } catch (...) {
    fault("answer_tile");
    return GRACEUI_FAULT;
  }
}

void forget(GraceUiConsumer consumer, std::uint32_t owner) noexcept {
  taps::drop(owner);
  // Its on_present callbacks first (D259): once this returns none of them is running or will be called again, so the
  // mod may unload; the wait is for the frame being drawn, if one is, and never the present thread's. Suspended, even
  // in that frame, it stays so by its id for the session, though GraceUI's own thread has not named it yet.
  const grace::abi::PresentHooks::Removed removed = session::present().remove_owner(consumer, owner);
  if (removed.suspended && session::suspend_present(removed.id)) {
    state::present_suspended.fetch_add(1, std::memory_order_relaxed);
    log_line("%s's on_present callbacks are suspended for this session (it disconnected before it was named)",
             removed.id);
  }
  // The panels, under their lock, then the holder: a request_input of the mod's on another thread either sees
  // its panel gone after its grant (and ends its own holder) or was granted before this reads the holder.
  desk::forget(static_cast<std::uint16_t>(owner));  // its windows leave the desktop, untold (G46)
  lists::forget(consumer, owner);  // its lists, and what waited to be told of them (D520)
  sheets::take_away(consumer);     // and their pictures (D524)
  capture::forget_mod(consumer, owner);  // its captures waiting are dropped, one in flight not kept (D369)
  session::panels().remove_owner(consumer);
  const grace::input::Holder holder = input::capture().holder();
  if (holder.holds() && holder.owner == owner && holder.kind != grace::input::Kind::menu) {
    input::close_holder(grace::input::Closed::released, holder.generation);
  }
  steam::dismiss_owner(owner);  // its Steam keyboard, whatever holder it was for, before its number is another's (D276)
  session::registry().retire_owner(consumer);
  spaces::registry().remove_owner(consumer);  // its space leaves the browser view, its commands' replies dropped
  input::hotkeys().remove_owner(static_cast<std::uint16_t>(owner));
  wake::forget(owner);  // its event stays, unset, for the number's next mod (D212)
  apply_world(session::world().remove(consumer));
}

}  // namespace grace::host::abi1
