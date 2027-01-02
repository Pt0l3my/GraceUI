// abi_table.cpp: ABI 1's table (D73, D131), the slots behind GraceUiApi1. Each slot is noexcept and answers through a
// catch-all (D110); each copies what the mod hands it out of the mod's memory before anything else, a struct by the
// smaller of the two sizes and a string by its length within its bound, and hands grace-host GraceUI's own copies.
//
// SAFETY: the raw pointers from callers here are the slots' arguments: a struct a mod passes, read only after its first
// four bytes, its size, have been read, and only as far as that size (and this header's) reaches; a string, read only
// for the length the mod gives and only after that length has been checked against the string's bound; an array a
// struct names (a texture's pixels, a face's data and ranges, a draw list's vertices, indices and commands), read only
// for the counts the struct gives, after grace-host has checked them against their bounds, straight into GraceUI's own
// store; and a struct GraceUI fills, written only as far as the size the mod set in it. Nothing is kept that points
// into a mod's memory, but for an on_present callback and its `user` (set_on_present, D259), kept as they are and
// never read here: grace-host's draw.cpp calls the one with the other, under its rule (5).
#include "abi_table.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

#include "grace/abi/drawlist.h"
#include "grace/abi/mod_log.h"
#include "grace/abi/text.h"
#include "grace/host/host.h"
#include "graceui.h"

namespace graceui {
namespace {

constexpr std::uint32_t kVersion = GRACEUI_VERSION_PACK(GRACEUI_BUILD_MAJOR, GRACEUI_BUILD_MINOR, GRACEUI_BUILD_PATCH);

// The sizes ABI 1.0 first gave the structs the slots built so far take: one below is refused (D73).
constexpr std::uint32_t kConnectRequest10 = 64;
constexpr std::uint32_t kConnectAnswer10 = 32;
constexpr std::uint32_t kNotice10 = 32;
static_assert(sizeof(GraceUiConnectRequest) >= kConnectRequest10 && sizeof(GraceUiConnectAnswer) >= kConnectAnswer10 &&
              sizeof(GraceUiNotice) >= kNotice10);
static_assert(sizeof(GraceUiDrawCommand) == grace::abi::kDrawCommandSize10, "a command as ABI 1.0 first gave it");

// A mod's struct, read as D73 says: the smaller of its size and ours, the rest zero; false if `in` is null or its size
// is below `first`.
template <class T>
bool read_in(const T* in, std::uint32_t first, T& out) noexcept {
  if (in == nullptr) {
    return false;
  }
  std::uint32_t size = 0;
  std::memcpy(&size, in, sizeof size);  // SAFETY: every struct a mod passes starts with its size
  if (size < first) {
    return false;
  }
  out = T{};
  std::memcpy(&out, in, size < sizeof(T) ? size : sizeof(T));  // SAFETY: the mod's size says this much is there
  out.size = static_cast<std::uint32_t>(sizeof(T));
  return true;
}

// A struct GraceUI fills: the smaller of the mod's size and ours, its own size field left as the mod set it. Its size is
// read once, here, and what is written goes by that reading: a mod's other thread that changes the field meanwhile
// changes nothing GraceUI does (L6). False if `out` is null or its size is below `first`.
template <class T>
bool can_write(const T* out, std::uint32_t first, std::uint32_t& size) noexcept {
  static_assert(sizeof(std::uint32_t) <= sizeof(T));
  if (out == nullptr || first < sizeof size) {
    return false;
  }
  std::memcpy(&size, out, sizeof size);  // SAFETY: as above
  return size >= first;
}

// `size` is can_write's reading, at least `first`, which is at least the size field's own four bytes.
template <class T>
void write_out(T* out, std::uint32_t size, const T& value) noexcept {
  const std::size_t bytes = size < sizeof(T) ? size : sizeof(T);
  // SAFETY: can_write checked `out` and read `size`; the size field itself is not overwritten.
  std::memcpy(reinterpret_cast<unsigned char*>(out) + sizeof size,
              reinterpret_cast<const unsigned char*>(&value) + sizeof size, bytes - sizeof size);
}

// A mod's string: copied into `buffer` if it is no longer than `N`, and seen as a view of that copy. A null pointer
// with a length of 0 is an empty string.
template <std::size_t N>
bool read_text(const char* text, std::uint64_t length, char (&buffer)[N], std::string_view& out) noexcept {
  if (length > N || (text == nullptr && length != 0)) {
    return false;
  }
  if (length != 0) {
    std::memcpy(buffer, text, static_cast<std::size_t>(length));  // SAFETY: `length` bytes, checked against N
  }
  out = std::string_view(buffer, static_cast<std::size_t>(length));
  return true;
}

// ---- The slots GraceUI 0.1 provides.

std::uint32_t has_cap(const char* name, std::uint64_t name_length) noexcept {
  try {
    char buffer[GRACEUI_ID_MAX];
    std::string_view view;
    return read_text(name, name_length, buffer, view) && grace::host::abi1::has_cap(view) ? 1u : 0u;
  } catch (...) {
    grace::host::abi1::fault("has_cap");
    return 0;
  }
}

GraceUiStatus connect(const GraceUiConnectRequest* request, GraceUiConnectAnswer* answer) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("connect");  // D259: no slot from inside a callback
    }
    std::uint32_t answer_size = 0;
    if (!can_write(answer, kConnectAnswer10, answer_size)) {
      grace::host::abi1::refused("connect", "an answer that is null or below its first size");
      return GRACEUI_REFUSED;
    }
    GraceUiConnectAnswer result{};
    result.graceui_version = kVersion;
    result.abi_minor = GRACEUI_ABI1_MINOR;
    grace::host::abi1::display_at_connect(result);  // ABI 1.2 (D180): written only as far as the mod's answer reaches
    GraceUiConnectRequest in{};
    char id[GRACEUI_ID_MAX];
    char name[GRACEUI_NAME_MAX];
    char caps[GRACEUI_CAPS_MAX];
    grace::abi::ConnectRequest copy;
    // Refused before the rules see it: a request below its first size, or a string longer than its bound.
    result.status = GRACEUI_REFUSED;
    if (!read_in(request, kConnectRequest10, in)) {
      result.reason = GRACEUI_REFUSED_ARGUMENT;
    } else if (!read_text(in.id, in.id_length, id, copy.id)) {
      result.reason = GRACEUI_REFUSED_ID;
    } else if (!read_text(in.name, in.name_length, name, copy.name)) {
      result.reason = GRACEUI_REFUSED_NAME;
    } else if (!read_text(in.caps, in.caps_length, caps, copy.caps)) {
      result.reason = GRACEUI_REFUSED_CAPS;
    }
    if (result.reason != 0) {
      grace::host::abi1::connect_refused(result.reason);
    } else {
      copy.abi_minor = in.abi_minor;
      copy.version = in.version;
      copy.floor = in.floor;
      const grace::abi::ConnectResult connected = grace::host::abi1::connect(copy);
      result.status = connected.status;
      result.reason = connected.reason;
      result.consumer = connected.handle;
      result.floor = connected.status == GRACEUI_TOO_OLD ? in.floor : 0;
    }
    write_out(answer, answer_size, result);
    return result.status;
  } catch (...) {
    grace::host::abi1::fault("connect");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus disconnect(GraceUiConsumer consumer) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("disconnect");  // D259: no slot from inside a callback
    }
    return grace::host::abi1::disconnect(consumer);
  } catch (...) {
    grace::host::abi1::fault("disconnect");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus notice(GraceUiConsumer consumer, const GraceUiNotice* notice_in) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("notice");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    GraceUiNotice in{};
    char text[GRACEUI_NOTICE_TEXT_MAX];
    std::string_view view;
    if (!read_in(notice_in, kNotice10, in) || !read_text(in.text, in.text_length, text, view)) {
      // A handle that names no mod answers so before anything about its arguments.
      const GraceUiStatus status = grace::host::abi1::not_yet(consumer);
      if (status == GRACEUI_NOT_CONNECTED) {
        return status;
      }
      grace::host::abi1::refused("notice", "a notice that is null, below its first size, or longer than 512 bytes");
      return GRACEUI_REFUSED;
    }
    return grace::host::abi1::notice(consumer, in.tone, in.key, in.duration_ms, view);
  } catch (...) {
    grace::host::abi1::fault("notice");
    return GRACEUI_FAULT;
  }
}

// ---- S10.4.c's slots: textures, faces and glyphs, panels and draw lists, input and the world-state providers.

// A handle that names no mod answers so before anything about its arguments; otherwise a struct that cannot be read is
// refused, with one log line for the slot.
GraceUiStatus refused_argument(GraceUiConsumer consumer, const char* slot, const char* why) noexcept {
  const GraceUiStatus status = grace::host::abi1::not_yet(consumer);
  if (status == GRACEUI_NOT_CONNECTED || status == GRACEUI_INACTIVE) {
    return status;
  }
  grace::host::abi1::refused(slot, why);
  return GRACEUI_REFUSED;
}

constexpr std::uint32_t kTexture10 = 32;
constexpr std::uint32_t kFace10 = 40;
constexpr std::uint32_t kGlyphTable10 = 48;
constexpr std::uint32_t kPanel10 = 32;
constexpr std::uint32_t kDrawList10 = 48;
constexpr std::uint32_t kInputRequest10 = 24;
constexpr std::uint32_t kInputAnswer10 = 56;
constexpr std::uint32_t kWorldState10 = 8;

GraceUiStatus register_texture(GraceUiConsumer consumer, const GraceUiTextureDesc* texture,
                               std::uint64_t* texture_id) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("register_texture");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    GraceUiTextureDesc in{};
    if (texture_id == nullptr || !read_in(texture, kTexture10, in) || in.format != GRACEUI_TEXTURE_RGBA8 ||
        in.reserved != 0 || in.pixels == nullptr || in.width == 0 || in.height == 0 ||
        std::uint64_t{in.row_bytes} < std::uint64_t{in.width} * 4) {
      return refused_argument(consumer, "register_texture",
                              "a texture that is null, below its first size, not RGBA8, or rows shorter than its width");
    }
    std::uint64_t id = 0;
    const GraceUiStatus status = grace::host::abi1::register_texture(
        consumer, in.width, in.height,
        [](const void* context, unsigned char* out) {
          // SAFETY: `context` is the GraceUiTextureDesc copied above; the mod's pixels hold `height` rows of
          // `row_bytes` each, of which the first `width * 4` bytes are read; `out` has `width * height * 4` bytes.
          const auto& desc = *static_cast<const GraceUiTextureDesc*>(context);
          const auto* rows = static_cast<const unsigned char*>(desc.pixels);
          const std::size_t row = std::size_t{desc.width} * 4;
          for (std::uint32_t y = 0; y < desc.height; ++y) {
            std::memcpy(out + y * row, rows + std::size_t{y} * desc.row_bytes, row);
          }
        },
        &in, id);
    if (status == GRACEUI_OK) {
      *texture_id = id;  // SAFETY: checked not null above
    }
    return status;
  } catch (...) {
    grace::host::abi1::fault("register_texture");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus register_face(GraceUiConsumer consumer, const GraceUiFaceDesc* face, std::uint32_t* face_id) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("register_face");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    GraceUiFaceDesc in{};
    if (face_id == nullptr || !read_in(face, kFace10, in) || in.data == nullptr ||
        (in.ranges == nullptr && in.range_count != 0) ||
        (in.flags & ~std::uint32_t{GRACEUI_FACE_SCALED | GRACEUI_FACE_EDGE | GRACEUI_FACE_SMALLER}) != 0) {
      return refused_argument(consumer, "register_face",
                              "a face that is null, below its first size, without data, or with a flag GraceUI does not "
                              "know");
    }
    std::uint32_t id = 0;
    // A face of 1.0's size is read with flags 0: baked at its pixel height, as before (D180).
    const GraceUiStatus status = grace::host::abi1::register_face(
        consumer, static_cast<float>(in.pixel_height), in.flags, in.data_length,
        in.ranges == nullptr ? 0 : in.range_count,
        [](const void* context, unsigned char* data, std::uint32_t* ranges) {
          // SAFETY: `context` is the GraceUiFaceDesc copied above, whose length and range count GraceUI bounded before
          // it made room: the mod's data holds `data_length` bytes and its ranges `range_count` pairs.
          const auto& desc = *static_cast<const GraceUiFaceDesc*>(context);
          std::memcpy(data, desc.data, static_cast<std::size_t>(desc.data_length));
          if (ranges != nullptr) {
            std::memcpy(ranges, desc.ranges, static_cast<std::size_t>(desc.range_count) * 2 * sizeof(std::uint32_t));
          }
        },
        &in, id);
    if (status == GRACEUI_OK) {
      *face_id = id;  // SAFETY: checked not null above
    }
    return status;
  } catch (...) {
    grace::host::abi1::fault("register_face");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus glyph_table(GraceUiConsumer consumer, std::uint32_t face_id, GraceUiGlyphTable* table) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("glyph_table");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    std::uint32_t table_size = 0;
    if (!can_write(table, kGlyphTable10, table_size)) {
      return refused_argument(consumer, "glyph_table", "an answer that is null or below its first size");
    }
    GraceUiGlyphTable result{};
    const GraceUiStatus status = grace::host::abi1::glyph_table(consumer, face_id, result);
    if (status == GRACEUI_OK) {
      write_out(table, table_size, result);
    }
    return status;
  } catch (...) {
    grace::host::abi1::fault("glyph_table");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus create_panel(GraceUiConsumer consumer, const GraceUiPanelDesc* panel, std::uint64_t* panel_id) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("create_panel");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    GraceUiPanelDesc in{};
    if (panel_id == nullptr || !read_in(panel, kPanel10, in)) {
      return refused_argument(consumer, "create_panel", "a panel that is null or below its first size");
    }
    grace::abi::PanelDesc desc;
    desc.layer = in.layer;
    desc.anchor = in.anchor;
    desc.flags = in.flags;
    desc.x = in.x;
    desc.y = in.y;
    desc.width = in.width;
    desc.height = in.height;
    std::uint64_t id = 0;
    const GraceUiStatus status = grace::host::abi1::create_panel(consumer, desc, id);
    if (status == GRACEUI_OK) {
      *panel_id = id;  // SAFETY: checked not null above
    }
    return status;
  } catch (...) {
    grace::host::abi1::fault("create_panel");
    return GRACEUI_FAULT;
  }
}

// What submit's copy reads: the list's header, copied, and the mod's stride.
struct ListSource {
  GraceUiDrawList list;
};

GraceUiStatus submit(GraceUiConsumer consumer, std::uint64_t panel_id, const GraceUiDrawList* list) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("submit");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    ListSource source{};
    if (!read_in(list, kDrawList10, source.list)) {
      return refused_argument(consumer, "submit", "a draw list that is null or below its first size");
    }
    const GraceUiDrawList& in = source.list;
    grace::host::abi1::ListShape shape;
    shape.vertex_count = in.vertex_count;
    shape.index_count = in.index_count;
    shape.command_count = in.command_count;
    shape.command_size = in.command_size;
    shape.atlas_generation = in.atlas_generation;
    shape.arrays = (in.vertex_count == 0 || in.vertices != nullptr) && (in.index_count == 0 || in.indices != nullptr) &&
                   (in.command_count == 0 || in.commands != nullptr);
    return grace::host::abi1::submit(
        consumer, panel_id, shape,
        [](const void* context, grace::abi::DrawListData& out) {
          // SAFETY: `context` is the ListSource above. GraceUI checked the counts against their bounds and the arrays
          // against null, and sized `out`'s vectors to the counts, before this runs: the mod's arrays hold that many
          // vertices and indices, and that many commands of `command_size` bytes each, of which the first
          // min(command_size, sizeof(GraceUiDrawCommand)) are read, the rest of each of GraceUI's left zero.
          const GraceUiDrawList& from = static_cast<const ListSource*>(context)->list;
          if (!out.vertices.empty()) {
            std::memcpy(out.vertices.data(), from.vertices, out.vertices.size() * sizeof(GraceUiDrawVert));
          }
          if (!out.indices.empty()) {
            std::memcpy(out.indices.data(), from.indices, out.indices.size() * sizeof(std::uint16_t));
          }
          const auto* commands = static_cast<const unsigned char*>(static_cast<const void*>(from.commands));
          const std::size_t read = from.command_size < sizeof(GraceUiDrawCommand) ? from.command_size
                                                                                  : sizeof(GraceUiDrawCommand);
          for (std::size_t i = 0; i < out.commands.size(); ++i) {
            out.commands[i] = GraceUiDrawCommand{};
            std::memcpy(&out.commands[i], commands + i * from.command_size, read);
          }
        },
        &source);
  } catch (...) {
    grace::host::abi1::fault("submit");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus show_panel(GraceUiConsumer consumer, std::uint64_t panel_id) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("show_panel");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    return grace::host::abi1::show_panel(consumer, panel_id, true);
  } catch (...) {
    grace::host::abi1::fault("show_panel");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus hide_panel(GraceUiConsumer consumer, std::uint64_t panel_id) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("hide_panel");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    return grace::host::abi1::show_panel(consumer, panel_id, false);
  } catch (...) {
    grace::host::abi1::fault("hide_panel");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus request_input(GraceUiConsumer consumer, const GraceUiInputRequest* request,
                            GraceUiInputAnswer* answer) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("request_input");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    GraceUiInputRequest in{};
    std::uint32_t answer_size = 0;
    if (!can_write(answer, kInputAnswer10, answer_size) || !read_in(request, kInputRequest10, in)) {
      return refused_argument(consumer, "request_input", "a request or answer that is null or below its first size");
    }
    GraceUiInputAnswer result{};
    // A 1.0 request is read with flags 0: its mod hears nothing of its input, as before (D176).
    // read_in kept the request's own size out of `in`: the pointer's start counts only from a request of 1.19's size.
    std::uint32_t given = 0;
    std::memcpy(&given, request, sizeof given);  // SAFETY: read_in checked the request is there and starts with its size
    const bool start_sized = given >= sizeof(GraceUiInputRequest);
    const GraceUiStatus status = grace::host::abi1::request_input(consumer, in.kind, in.wants, in.panel, in.flags,
                                                                  result, start_sized, in.pointer_x, in.pointer_y);
    if (status == GRACEUI_OK) {
      write_out(answer, answer_size, result);
    }
    return status;
  } catch (...) {
    grace::host::abi1::fault("request_input");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus release_input(GraceUiConsumer consumer) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("release_input");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    return grace::host::abi1::release_input(consumer);
  } catch (...) {
    grace::host::abi1::fault("release_input");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus set_world_state(GraceUiConsumer consumer, const GraceUiWorldState* state) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("set_world_state");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    GraceUiWorldState in{};
    if (!read_in(state, kWorldState10, in)) {
      return refused_argument(consumer, "set_world_state", "a state that is null or below its first size");
    }
    return grace::host::abi1::set_world_state(consumer, in.flags);
  } catch (...) {
    grace::host::abi1::fault("set_world_state");
    return GRACEUI_FAULT;
  }
}

// ---- D155's slots: hotkeys, and poll's hotkey events.

constexpr std::uint32_t kHotkey10 = 48;
constexpr std::uint32_t kHotkey113 = 64;    // with the page key's `opens`, ABI 1.13 (D306)
constexpr std::uint32_t kEvent10 = 16;
constexpr std::uint32_t kEvent02 = 48;       // with reply, frame, frame_capacity and frame_length (D169)
constexpr std::uint32_t kEvent11 = 104;      // with a holder's fields, ABI 1.1 (D176)
constexpr std::uint32_t kEvent12 = 136;      // with the display's fields, ABI 1.2 (D180)
constexpr std::uint32_t kEvent16 = 160;      // with a file's fields, ABI 1.6 (D226)
constexpr std::uint32_t kEvent19 = 168;      // with Plain text, ABI 1.9 (D268)
constexpr std::uint32_t kEvent116 = 192;     // with a window's fields, ABI 1.16 (G46)
constexpr std::uint32_t kEvent117 = 216;     // with a capture's end, ABI 1.17 (D369)
constexpr std::uint32_t kEvent118 = 224;     // with a bytes capture's length, ABI 1.18 (D373)
constexpr std::uint32_t kEvent123 = 232;     // with how a shown picture went, ABI 1.23 (D434)
constexpr std::uint32_t kEvent127 = 240;     // with what was chosen in a list, ABI 1.27 (D520)
constexpr std::uint32_t kPlace127 = 120;     // GraceUiPlace as ABI 1.27 first gave it
constexpr std::uint32_t kSpaceDesc02 = 64;   // GraceUiSpaceDesc as GraceUI 0.2 first gave it
constexpr std::uint32_t kCaret11 = 32;       // GraceUiCaret as ABI 1.1 first gave it
constexpr std::uint64_t kPagesMax = 1u << 20;  // a space's page data or settings description: 1 MiB (EST)
static_assert(sizeof(GraceUiEvent) == kEvent127 && offsetof(GraceUiPlace, front) == kPlace127 && kEvent123 < kEvent127 &&
              kEvent118 < kEvent123 && kEvent117 < kEvent118 && kEvent116 < kEvent117 && kEvent19 < kEvent116 && sizeof(GraceUiSpaceDesc) == kSpaceDesc02 &&
              sizeof(GraceUiCaret) == kCaret11);

GraceUiStatus register_hotkey(GraceUiConsumer consumer, const GraceUiHotkeyDesc* hotkey,
                              std::uint32_t* hotkey_id) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("register_hotkey");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    GraceUiHotkeyDesc in{};
    char action[GRACEUI_ID_MAX];
    char name[GRACEUI_NAME_MAX];
    std::string_view action_view;
    std::string_view name_view;
    if (hotkey_id == nullptr || !read_in(hotkey, kHotkey10, in) ||
        !read_text(in.action, in.action_length, action, action_view) ||
        !read_text(in.name, in.name_length, name, name_view)) {
      return refused_argument(consumer, "register_hotkey",
                              "a hotkey that is null, below its first size, or with an action or name too long");
    }
    // ABI 1.13's page key (D306): read_in leaves it zero, an ordinary hotkey, for a desc of an older size.
    static_assert(sizeof(GraceUiHotkeyDesc) == kHotkey113);
    char opens[64];  // a page id: 1 to 64 bytes, checked by the host (D306)
    std::string_view opens_view;
    if ((in.opens != nullptr || in.opens_length != 0) && !read_text(in.opens, in.opens_length, opens, opens_view)) {
      return refused_argument(consumer, "register_hotkey", "a page key whose page id is null or too long");
    }
    std::uint32_t id = 0;
    const GraceUiStatus status = grace::host::abi1::register_hotkey(consumer, in.key, in.modifiers, in.pad_chord,
                                                                    action_view, name_view, opens_view, id);
    if (status == GRACEUI_OK || status == GRACEUI_UNBOUND) {
      *hotkey_id = id;  // SAFETY: checked not null above
    }
    return status;
  } catch (...) {
    grace::host::abi1::fault("register_hotkey");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus poll(GraceUiConsumer consumer, GraceUiEvent* event) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("poll");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    std::uint32_t event_size = 0;
    if (!can_write(event, kEvent10, event_size)) {
      return refused_argument(consumer, "poll", "an event that is null or below its first size");
    }
    GraceUiEvent out{};
    out.size = static_cast<std::uint32_t>(sizeof out);
    // From 0.2 (D169): an event that holds the frame's fields takes the space's events too, into the mod's buffer.
    const bool protocol = event_size >= kEvent02;
    if (protocol) {
      GraceUiEvent in{};
      read_in(event, kEvent02, in);
      out.frame = in.frame;
      out.frame_capacity = in.frame == nullptr ? 0 : in.frame_capacity;
      if (event_size >= kEvent16) {
        out.file = in.file;  // ABI 1.6 (D226): the mod's buffer for a file command's file
        out.file_capacity = in.file == nullptr ? 0 : in.file_capacity;
      }
    }
    // ABI 1.1 (D176): an event that holds a holder's fields takes the mod's holder's events too.
    // ABI 1.2 (D180): one of 1.2's size takes the display's event too.
    const GraceUiStatus status =
        grace::host::abi1::poll(consumer, out, protocol, event_size >= kEvent11, event_size >= kEvent12,
                                event_size >= kEvent16, event_size >= kEvent116, event_size >= kEvent117,
                                event_size >= kEvent123, event_size >= kEvent127);
    if (status == GRACEUI_OK || status == GRACEUI_FULL) {
      write_out(event, event_size, out);
    }
    return status;
  } catch (...) {
    grace::host::abi1::fault("poll");
    return GRACEUI_FAULT;
  }
}

// ---- D169's slots: a mod's space, the bridge protocol's frames across the ABI.

// A mod's JSON, seen whole within the call: null with a length of 0 is empty; longer than `limit` fails.
bool frame_text(const char* text, std::uint64_t length, std::uint64_t limit, std::string_view& out) noexcept {
  if (length > limit || (text == nullptr && length != 0)) {
    return false;
  }
  out = length == 0 ? std::string_view() : std::string_view(text, static_cast<std::size_t>(length));
  return true;
}

GraceUiStatus register_pages(GraceUiConsumer consumer, const GraceUiSpaceDesc* space) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("register_pages");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    GraceUiSpaceDesc in{};
    std::string_view pages;
    std::string_view settings;
    std::string_view increment;
    if (!read_in(space, kSpaceDesc02, in) || !frame_text(in.pages, in.pages_length, kPagesMax, pages) ||
        !frame_text(in.settings, in.settings_length, kPagesMax, settings) ||
        !frame_text(in.increment, in.increment_length, 16, increment)) {
      return refused_argument(consumer, "register_pages", "a space that is null, below its first size, or too long");
    }
    // Copied before the registry parses them: a mod's other thread that changes its buffers meanwhile changes nothing.
    const std::string pages_copy(pages);
    const std::string settings_copy(settings);
    const std::string increment_copy(increment);
    return grace::host::abi1::register_pages(consumer, in.views, in.version, pages_copy, settings_copy, increment_copy);
  } catch (...) {
    grace::host::abi1::fault("register_pages");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus publish(GraceUiConsumer consumer, const char* frame, std::uint64_t frame_length) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("publish");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    std::string_view text;
    if (!frame_text(frame, frame_length, GRACEUI_FRAME_TO_PAGE_MAX, text) || text.empty()) {
      return refused_argument(consumer, "publish", "a frame that is null, empty or too long");
    }
    const std::string copy(text);
    return grace::host::abi1::publish(consumer, copy);
  } catch (...) {
    grace::host::abi1::fault("publish");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus answer(GraceUiConsumer consumer, std::uint64_t reply, const char* frame,
                     std::uint64_t frame_length) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("answer");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    std::string_view text;
    if (!frame_text(frame, frame_length, GRACEUI_FRAME_TO_PAGE_MAX, text) || text.empty()) {
      return refused_argument(consumer, "answer", "a frame that is null, empty or too long");
    }
    const std::string copy(text);
    return grace::host::abi1::answer(consumer, reply, copy);
  } catch (...) {
    grace::host::abi1::fault("answer");
    return GRACEUI_FAULT;
  }
}
GraceUiStatus log(GraceUiConsumer consumer, std::uint32_t level, const char* text, std::uint64_t length) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("log");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    std::string_view view;
    if (!frame_text(text, length, grace::abi::kModLogTextMax, view)) {
      return refused_argument(consumer, "log", "a text that is null with a length, or longer than 4096 bytes");
    }
    // Copied first (D110): a mod's other thread that changes its buffer meanwhile changes nothing.
    const std::string copy(view);
    return grace::host::abi1::log(consumer, level, copy);
  } catch (...) {
    grace::host::abi1::fault("log");
    return GRACEUI_FAULT;
  }
}

// ---- ABI 1.1's slot (D176).

GraceUiStatus set_caret(GraceUiConsumer consumer, const GraceUiCaret* caret) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("set_caret");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    GraceUiCaret in{};
    if (!read_in(caret, kCaret11, in)) {
      return refused_argument(consumer, "set_caret", "a caret that is null or below its first size");
    }
    return grace::host::abi1::set_caret(consumer, in.panel, in.x, in.y, in.height);
  } catch (...) {
    grace::host::abi1::fault("set_caret");
    return GRACEUI_FAULT;
  }
}

// ---- ABI 1.4's slot (D210).

GraceUiStatus describe_hotkey(GraceUiConsumer consumer, std::uint32_t hotkey_id, GraceUiHotkeyBinding* binding) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("describe_hotkey");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    if (binding == nullptr || binding->size < sizeof(GraceUiHotkeyBinding)) {
      return refused_argument(consumer, "describe_hotkey", "a binding that is null or below 1.4's size");
    }
    GraceUiHotkeyBinding out{};
    out.size = binding->size;
    const GraceUiStatus status = grace::host::abi1::describe_hotkey(consumer, hotkey_id, out);
    if (status == GRACEUI_OK) {
      out.size = binding->size;
      *binding = out;  // 1.4's size, which the check above guarantees the caller's struct has
    }
    return status;
  } catch (...) {
    grace::host::abi1::fault("describe_hotkey");
    return GRACEUI_FAULT;
  }
}

// ---- ABI 1.5's slot (D212).

GraceUiStatus wake_event(GraceUiConsumer consumer, void** event) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("wake_event");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    if (event == nullptr) {
      return refused_argument(consumer, "wake_event", "a null place for the handle");
    }
    void* handle = nullptr;
    const GraceUiStatus status = grace::host::abi1::wake_event(consumer, handle);
    *event = status == GRACEUI_OK ? handle : nullptr;
    return status;
  } catch (...) {
    grace::host::abi1::fault("wake_event");
    return GRACEUI_FAULT;
  }
}

// ---- ABI 1.8's slot (D259).

constexpr std::uint32_t kPresentHook18 = 32;
static_assert(sizeof(GraceUiPresentHook) >= kPresentHook18);

GraceUiStatus set_on_present(GraceUiConsumer consumer, std::uint64_t panel_id, const GraceUiPresentHook* hook) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("set_on_present");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    GraceUiPresentHook in{};
    if (!read_in(hook, kPresentHook18, in)) {
      return refused_argument(consumer, "set_on_present", "a hook that is null or below 1.8's size");
    }
    grace::abi::PresentHookDesc desc;
    desc.callback = in.callback;  // SAFETY: a pointer kept, never read here: rule (5) of grace-host's draw.cpp calls it
    desc.user = in.user;
    if (in.callback != nullptr) {
      desc.vertex_capacity = in.vertex_capacity;
      desc.index_capacity = in.index_capacity;
      desc.command_capacity = in.command_capacity;
    }
    return grace::host::abi1::set_on_present(consumer, panel_id, desc);
  } catch (...) {
    grace::host::abi1::fault("set_on_present");
    return GRACEUI_FAULT;
  }
}

// ---- ABI 1.10's slot (D276).

constexpr std::uint32_t kPadKeyboard110 = 32;  // GraceUiPadKeyboard as ABI 1.10 first gave it
static_assert(sizeof(GraceUiPadKeyboard) >= kPadKeyboard110);

GraceUiStatus pad_keyboard(GraceUiConsumer consumer, const GraceUiPadKeyboard* keyboard) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("pad_keyboard");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    if (keyboard == nullptr) {
      return grace::host::abi1::pad_keyboard(consumer, false, 0, 0, 0, 0, 0, 0);  // closes the mod's
    }
    GraceUiPadKeyboard in{};
    if (!read_in(keyboard, kPadKeyboard110, in)) {
      return refused_argument(consumer, "pad_keyboard", "a keyboard below its first size");
    }
    return grace::host::abi1::pad_keyboard(consumer, true, in.mode, in.panel, in.x, in.y, in.width, in.height);
  } catch (...) {
    grace::host::abi1::fault("pad_keyboard");
    return GRACEUI_FAULT;
  }
}

// ---- ABI 1.11's slot (D280).

GraceUiStatus set_hotkey_enabled(GraceUiConsumer consumer, std::uint32_t hotkey_id, std::uint32_t enabled) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("set_hotkey_enabled");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    return grace::host::abi1::set_hotkey_enabled(consumer, hotkey_id, enabled != 0);
  } catch (...) {
    grace::host::abi1::fault("set_hotkey_enabled");
    return GRACEUI_FAULT;
  }
}

// ---- ABI 1.12's slot (D298).

constexpr std::uint32_t kTile112 = 24;  // GraceUiTile as ABI 1.12 first gave it

GraceUiStatus set_panel_bounds(GraceUiConsumer consumer, std::uint64_t panel_id,
                               const GraceUiPanelDesc* bounds) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("set_panel_bounds");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    GraceUiPanelDesc in{};
    if (!read_in(bounds, kPanel10, in)) {
      return refused_argument(consumer, "set_panel_bounds", "bounds that are null or below their first size");
    }
    grace::abi::PanelDesc desc;
    desc.layer = in.layer;
    desc.anchor = in.anchor;
    desc.flags = in.flags;
    desc.x = in.x;
    desc.y = in.y;
    desc.width = in.width;
    desc.height = in.height;
    return grace::host::abi1::set_panel_bounds(consumer, panel_id, desc);
  } catch (...) {
    grace::host::abi1::fault("set_panel_bounds");
    return GRACEUI_FAULT;
  }
}

// ---- ABI 1.16 (G46): windows in GraceUI's desktop.
constexpr std::uint32_t kWindow116 = 80;  // GraceUiWindowDesc as ABI 1.16 first gave it
static_assert(sizeof(GraceUiWindowDesc) == kWindow116);
constexpr std::uint32_t kWindowFlags = GRACEUI_WINDOW_RESIZABLE | GRACEUI_WINDOW_TAKES_ESCAPE;

GraceUiStatus create_window(GraceUiConsumer consumer, const GraceUiWindowDesc* window,
                            std::uint64_t* panel_id) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("create_window");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    GraceUiWindowDesc in{};
    if (panel_id == nullptr || !read_in(window, kWindow116, in)) {
      return refused_argument(consumer, "create_window", "a window or an id that is null or below its first size");
    }
    if ((in.flags & ~kWindowFlags) != 0 || in.reserved != 0 || in.title_length > grace::desktop::kTitleBytes ||
        (in.title_length != 0 && in.title == nullptr) || in.key == nullptr || in.key_length == 0 ||
        in.key_length > grace::desktop::kKeyBytes ||
        (in.title_length != 0 &&
         !grace::abi::valid_name(std::string_view(in.title, static_cast<std::size_t>(in.title_length))))) {
      return refused_argument(consumer, "create_window", "a window whose flags, title or key are not valid");
    }
    grace::desktop::WindowSpec spec;
    spec.title = std::string_view(in.title != nullptr ? in.title : "", static_cast<std::size_t>(in.title_length));
    spec.key = std::string_view(in.key, static_cast<std::size_t>(in.key_length));
    spec.width = in.width;
    spec.height = in.height;
    spec.min_w = in.min_width;
    spec.min_h = in.min_height;
    spec.max_w = in.max_width;
    spec.max_h = in.max_height;
    spec.anchor = in.anchor;
    spec.x = in.x;
    spec.y = in.y;
    spec.resizable = (in.flags & GRACEUI_WINDOW_RESIZABLE) != 0;
    spec.takes_escape = (in.flags & GRACEUI_WINDOW_TAKES_ESCAPE) != 0;
    std::uint64_t id = 0;
    const GraceUiStatus status = grace::host::abi1::create_window(consumer, spec, id);
    if (status == GRACEUI_OK) {
      *panel_id = id;  // SAFETY: checked not null above
    }
    return status;
  } catch (...) {
    grace::host::abi1::fault("create_window");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus open_window(GraceUiConsumer consumer, std::uint64_t panel_id, GraceUiInputAnswer* answer) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("open_window");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    std::uint32_t answer_size = 0;
    if (!can_write(answer, kInputAnswer10, answer_size)) {
      return refused_argument(consumer, "open_window", "an answer that is null or below its first size");
    }
    GraceUiInputAnswer result{};
    const GraceUiStatus status = grace::host::abi1::open_window(consumer, panel_id, result);
    if (status == GRACEUI_OK) {
      write_out(answer, answer_size, result);
    }
    return status;
  } catch (...) {
    grace::host::abi1::fault("open_window");
    return GRACEUI_FAULT;
  }
}

// ---- ABI 1.17 (D369): pictures.
constexpr std::uint32_t kCapture117 = 40;  // GraceUiCaptureRequest as ABI 1.17 first gave it
constexpr std::uint32_t kCapture118 = 48;  // with longest_side, ABI 1.18 (D373)
static_assert(sizeof(GraceUiCaptureRequest) == kCapture118);

GraceUiStatus capture(GraceUiConsumer consumer, const GraceUiCaptureRequest* request, std::uint64_t* ticket) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("capture");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    GraceUiCaptureRequest in{};
    if (ticket == nullptr || !read_in(request, kCapture117, in)) {
      return refused_argument(consumer, "capture", "a request or a ticket that is null or below its first size");
    }
    if (in.reserved118 != 0) {
      return refused_argument(consumer, "capture", "a request whose reserved field is not 0");
    }
    std::uint64_t made = 0;
    const GraceUiStatus status = grace::host::abi1::capture(consumer, in, made);
    *ticket = made;  // SAFETY: checked not null above; 0 unless GRACEUI_OK
    return status;
  } catch (...) {
    grace::host::abi1::fault("capture");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus forget_pictures(GraceUiConsumer consumer, const char* prefix, std::uint64_t prefix_length) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("forget_pictures");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    return grace::host::abi1::forget_pictures(consumer, prefix, prefix_length);
  } catch (...) {
    grace::host::abi1::fault("forget_pictures");
    return GRACEUI_FAULT;
  }
}

// ---- ABI 1.18 (D373): a capture's bytes for its mod.
GraceUiStatus take_capture(GraceUiConsumer consumer, std::uint64_t ticket, std::uint8_t* buffer, std::uint64_t capacity,
                           std::uint64_t* length) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("take_capture");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    if (length == nullptr) {
      return refused_argument(consumer, "take_capture", "a length that is null");
    }
    std::uint64_t size = 0;
    const GraceUiStatus status =
        grace::host::abi1::take_capture(consumer, ticket, buffer, buffer == nullptr ? 0 : capacity, size);
    *length = size;  // SAFETY: checked not null above
    return status;
  } catch (...) {
    grace::host::abi1::fault("take_capture");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus answer_tile(GraceUiConsumer consumer, std::uint64_t reply, const GraceUiTile* tile) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("answer_tile");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    GraceUiTile in{};
    if (!read_in(tile, kTile112, in)) {
      return refused_argument(consumer, "answer_tile", "a tile that is null or below its first size");
    }
    const bool with_bytes = in.status == GRACEUI_TILE_BYTES;
    if (with_bytes ? in.bytes == nullptr || (in.length != GRACEUI_TILE_IMAGE_LENGTH &&
                                             in.length != GRACEUI_TILE_HEIGHT_LENGTH)
                   : in.bytes != nullptr || in.length != 0) {
      return refused_argument(consumer, "answer_tile", "bytes that are not a tile's, or bytes with none or stale");
    }
    // SAFETY: the mod's length is one of the two formats', checked above, and its bytes are there for the call (D298);
    // the server copies them before this returns.
    const std::span<const std::uint8_t> bytes(in.bytes, with_bytes ? static_cast<std::size_t>(in.length) : 0);
    return grace::host::abi1::answer_tile(consumer, reply, in.status, bytes);
  } catch (...) {
    grace::host::abi1::fault("answer_tile");
    return GRACEUI_FAULT;
  }
}

// ---- ABI 1.19's slots (D374).

GraceUiStatus set_input_wants(GraceUiConsumer consumer, std::uint32_t wants) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("set_input_wants");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    return grace::host::abi1::set_input_wants(consumer, wants);
  } catch (...) {
    grace::host::abi1::fault("set_input_wants");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus set_pointer_shape(GraceUiConsumer consumer, std::uint32_t shape) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("set_pointer_shape");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    return grace::host::abi1::set_pointer_shape(consumer, shape);
  } catch (...) {
    grace::host::abi1::fault("set_pointer_shape");
    return GRACEUI_FAULT;
  }
}

// ---- ABI 1.20's slot (D375).

GraceUiStatus open_page(GraceUiConsumer consumer, const char* page, std::uint64_t page_length,
                        GraceUiInputAnswer* answer) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("open_page");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    std::uint32_t answer_size = 0;
    if (!can_write(answer, kInputAnswer10, answer_size)) {
      return refused_argument(consumer, "open_page", "an answer that is null or below its first size");
    }
    char text[64];  // a page id: 1 to 64 bytes, checked by the host
    std::string_view page_view;
    if (page_length == 0 || !read_text(page, page_length, text, page_view)) {
      return refused_argument(consumer, "open_page", "a page id that is empty or longer than 64 bytes");
    }
    GraceUiInputAnswer result{};
    const GraceUiStatus status = grace::host::abi1::open_page(consumer, page_view, result);
    if (status == GRACEUI_OK) {
      write_out(answer, answer_size, result);
    }
    return status;
  } catch (...) {
    grace::host::abi1::fault("open_page");
    return GRACEUI_FAULT;
  }
}

// ---- ABI 1.22's slots (D408).

constexpr std::uint32_t kBrowserView10 = 24;

GraceUiStatus browser_view(GraceUiConsumer consumer, GraceUiBrowserView* view) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("browser_view");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);
    std::uint32_t size = 0;
    if (!can_write(view, kBrowserView10, size)) {
      return refused_argument(consumer, "browser_view", "a struct that is null or below its first size");
    }
    GraceUiBrowserView out{};
    const GraceUiStatus status = grace::host::abi1::browser_view(consumer, out);
    if (status == GRACEUI_OK) {
      write_out(view, size, out);
    }
    return status;
  } catch (...) {
    grace::host::abi1::fault("browser_view");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus stop_serving(GraceUiConsumer consumer) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("stop_serving");
    }
    const grace::host::abi1::Call call(consumer);
    return grace::host::abi1::stop_serving(consumer);
  } catch (...) {
    grace::host::abi1::fault("stop_serving");
    return GRACEUI_FAULT;
  }
}

// ---- ABI 1.23 (D434): a kept picture in the mod's own panels.
constexpr std::uint32_t kPicture123 = 24;
static_assert(sizeof(GraceUiPictureRequest) == kPicture123);

GraceUiStatus show_picture(GraceUiConsumer consumer, const GraceUiPictureRequest* request,
                           std::uint64_t* texture_id) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("show_picture");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    GraceUiPictureRequest in{};
    if (texture_id == nullptr || !read_in(request, kPicture123, in)) {
      return refused_argument(consumer, "show_picture", "a request or an id that is null or below its first size");
    }
    char buffer[64] = {};  // a key's length at most (grace-pictures' kKeyMax)
    std::string_view key;
    if (in.key_length != 0 && !read_text(in.key, in.key_length, buffer, key)) {
      return refused_argument(consumer, "show_picture", "a key that is null or longer than a key can be");
    }
    std::uint64_t texture = 0;
    const GraceUiStatus status = grace::host::abi1::show_picture(consumer, key, in.longest_side, texture);
    *texture_id = texture;  // SAFETY: checked not null above; 0 unless GRACEUI_OK
    return status;
  } catch (...) {
    grace::host::abi1::fault("show_picture");
    return GRACEUI_FAULT;
  }
}

// ---- ABI 1.24 (D464): a file with a command's answer.
constexpr std::uint32_t kFile124 = 40;
static_assert(sizeof(GraceUiFile) == kFile124);

GraceUiStatus answer_file(GraceUiConsumer consumer, std::uint64_t reply, const char* frame, std::uint64_t frame_length,
                          const GraceUiFile* file) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("answer_file");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    std::string_view text;
    if (!frame_text(frame, frame_length, GRACEUI_FRAME_TO_PAGE_MAX, text) || text.empty()) {
      return refused_argument(consumer, "answer_file", "a frame that is null, empty or too long");
    }
    GraceUiFile in{};
    if (!read_in(file, kFile124, in) || in.bytes == nullptr || in.length == 0 || in.length > GRACEUI_FILE_MAX) {
      return refused_argument(consumer, "answer_file", "a file that is null, below its first size, empty or too long");
    }
    char buffer[GRACEUI_FILE_NAME_MAX] = {};
    std::string_view name;
    if (!read_text(in.name, in.name_length, buffer, name) || name.empty()) {
      return refused_argument(consumer, "answer_file", "a file's name that is null, empty or too long");
    }
    const std::string copy(text);
    // SAFETY: the mod's length is at most GRACEUI_FILE_MAX, checked above, and its bytes are there for the call (D464);
    // the server copies them before this returns.
    const std::span<const std::uint8_t> bytes(in.bytes, static_cast<std::size_t>(in.length));
    return grace::host::abi1::answer_file(consumer, reply, copy, name, bytes);
  } catch (...) {
    grace::host::abi1::fault("answer_file");
    return GRACEUI_FAULT;
  }
}

// ---- ABI 1.27's slots (G54, D519, D520).

GraceUiStatus set_panel_place(GraceUiConsumer consumer, std::uint64_t panel_id, const GraceUiPlace* place) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("set_panel_place");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    GraceUiPlace in{};
    if (place != nullptr && !read_in(place, kPlace127, in)) {
      return refused_argument(consumer, "set_panel_place", "a place below its first size");
    }
    // What stands before it is the mod's own memory, lent for this call: copied here, each rod by the size the mod says.
    std::array<GraceUiCapsule, GRACEUI_FRONT_MAX> front{};
    if (in.front_count != 0 && place->size >= offsetof(GraceUiPlace, front_size) + sizeof in.front_size) {
      if (in.front == nullptr || in.front_count > GRACEUI_FRONT_MAX || in.front_size < sizeof(GraceUiCapsule)) {
        return refused_argument(consumer, "set_panel_place", "what stands before it is null, too many, or too small");
      }
      for (std::uint32_t i = 0; i < in.front_count; ++i) {
        // SAFETY: the mod's array of front_count times front_size bytes, as the header asks for.
        std::memcpy(&front[i], reinterpret_cast<const unsigned char*>(in.front) + std::size_t{i} * in.front_size,
                    sizeof(GraceUiCapsule));
      }
      in.front = front.data();
    } else {
      in.front = nullptr;
      in.front_count = 0;
    }
    return grace::host::abi1::set_panel_place(consumer, panel_id, place != nullptr ? &in : nullptr);
  } catch (...) {
    grace::host::abi1::fault("set_panel_place");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus set_panel_list(GraceUiConsumer consumer, std::uint64_t panel_id, const char* json,
                             std::uint64_t length) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("set_panel_list");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    if (json == nullptr && length == 0) {
      return grace::host::abi1::set_panel_list(consumer, panel_id, std::string_view(), true);
    }
    std::string_view text;
    if (!frame_text(json, length, GRACEUI_LIST_BYTES_MAX, text) || text.empty()) {
      return refused_argument(consumer, "set_panel_list", "a list that is null with a length, empty or too long");
    }
    // Copied before it is parsed: a mod's other thread that changes its buffer meanwhile changes nothing.
    const std::string copy(text);
    return grace::host::abi1::set_panel_list(consumer, panel_id, copy, false);
  } catch (...) {
    grace::host::abi1::fault("set_panel_list");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus set_list_pictures(GraceUiConsumer consumer, const GraceUiPictureSheet* sheet) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("set_list_pictures");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    if (sheet == nullptr) {
      return grace::host::abi1::set_list_pictures(consumer, nullptr);
    }
    if (sheet->size < sizeof(GraceUiPictureSheet)) {
      return refused_argument(consumer, "set_list_pictures", "a sheet below its first size");
    }
    const GraceUiPictureSheet copy = *sheet;
    return grace::host::abi1::set_list_pictures(consumer, &copy);
  } catch (...) {
    grace::host::abi1::fault("set_list_pictures");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus tap_list(GraceUiConsumer consumer, const GraceUiListTap* tap, GraceUiTapAnswer* answer) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("tap_list");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    GraceUiListTap in{};
    std::uint32_t answer_size = 0;
    if (!read_in(tap, sizeof(GraceUiListTap), in) || !can_write(answer, sizeof(GraceUiTapAnswer), answer_size)) {
      return refused_argument(consumer, "tap_list", "a tap or an answer that is null or below its first size");
    }
    GraceUiTapAnswer out{};
    const GraceUiStatus status = grace::host::abi1::tap_list(consumer, in.action, in.key, in.where, out);
    if (status == GRACEUI_OK) {
      write_out(answer, answer_size, out);
    }
    return status;
  } catch (...) {
    grace::host::abi1::fault("tap_list");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus hold_back_player(GraceUiConsumer consumer, GraceUiTapAnswer* answer) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("hold_back_player");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    std::uint32_t answer_size = 0;
    if (!can_write(answer, sizeof(GraceUiTapAnswer), answer_size)) {
      return refused_argument(consumer, "hold_back_player", "an answer that is null or below its first size");
    }
    GraceUiTapAnswer out{};
    const GraceUiStatus status = grace::host::abi1::hold_back_player(consumer, out);
    if (status == GRACEUI_OK) {
      write_out(answer, answer_size, out);
    }
    return status;
  } catch (...) {
    grace::host::abi1::fault("hold_back_player");
    return GRACEUI_FAULT;
  }
}

GraceUiStatus set_pointer_list(GraceUiConsumer consumer, std::uint64_t panel) noexcept {
  try {
    if (grace::host::abi1::in_present_callback()) {
      return grace::host::abi1::refused_in_callback("set_pointer_list");  // D259: no slot from inside a callback
    }
    const grace::host::abi1::Call call(consumer);  // counted until it returns (0.2.108)
    return grace::host::abi1::set_pointer_list(consumer, panel);
  } catch (...) {
    grace::host::abi1::fault("set_pointer_list");
    return GRACEUI_FAULT;
  }
}

constinit const GraceUiApi1 kTable = {
    sizeof(GraceUiApi1),
    GRACEUI_ABI1_MINOR,
    kVersion,
    0,
    &has_cap,
    &connect,
    &disconnect,
    &register_pages,
    &publish,
    &poll,
    &answer,
    &register_texture,
    &register_face,
    &glyph_table,
    &create_panel,
    &submit,
    &show_panel,
    &hide_panel,
    &request_input,
    &release_input,
    &register_hotkey,
    &notice,
    &set_world_state,
    &log,
    &set_caret,
    &describe_hotkey,
    &wake_event,
    &set_on_present,
    &pad_keyboard,
    &set_hotkey_enabled,
    &answer_tile,
    &set_panel_bounds,
    &create_window,
    &open_window,
    &capture,
    &forget_pictures,
    &take_capture,
    &set_input_wants,
    &set_pointer_shape,
    &open_page,
    &browser_view,
    &stop_serving,
    &show_picture,
    &answer_file,
    &set_panel_place,
    &set_panel_list,
    &set_list_pictures,
    &tap_list,
    &hold_back_player,
    &set_pointer_list,
};

}  // namespace

const GraceUiApi1* table1() noexcept { return &kTable; }

}  // namespace graceui
