/* SPDX-License-Identifier: MIT */
/*
 * graceui_mock.c: the mock of GraceUI's ABI 1 (graceui_mock.h, D285). One mock in the process, its state below; every
 * slot records its call, then answers as GraceUI does for what a mod's test needs (src/graceui/abi_table.cpp and
 * src/grace-host/ are the reference). Pure C99, the standard library alone.
 */
#include "graceui_mock.h"

#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>
#include <string.h>

#define MOCK_QUEUE_MAX 256u      /* a mod's events waiting, as GraceUI's holder queue holds */
#define MOCK_HOTKEYS_MAX 64u     /* the session's hotkeys (GraceUI's GRACEUI_HOTKEYS_MAX, EST) */
#define MOCK_HOTKEY_IDS 1024u    /* hotkeys registered in one test, the disconnected ones' among them */
#define MOCK_PANEL_IDS 1024u     /* panels created in one test */
#define MOCK_REPLIES_MAX 1024u   /* commands queued in one test */
#define MOCK_SPACES_MAX 16u      /* mods' spaces in a session (EST) */
#define MOCK_CALLS_PER_CHUNK 1024u
#define MOCK_CHUNKS_MAX 4096u    /* 4,194,304 calls in one test */
#define MOCK_CAPS_MAX 1024u
#define MOCK_FIRST_FACE 16u      /* mods' faces after GraceUI's own (grace-abi's kFirstModFace) */
#define MOCK_COMMAND_SIZE_10 40u /* GraceUiDrawCommand's size at ABI 1.0: the least stride GraceUI reads */
#define MOCK_TEXTURE_BYTES_ALL (64ull << 20)
#define MOCK_PAGES_MAX (1ull << 20) /* a space's page data or settings description (EST) */
#define MOCK_LOG_TEXT_MAX 4096u  /* the most of a log line the mock keeps */
#define MOCK_MENU_KEY 0x74u      /* F5, GraceUI's menu key by default: taken for every mod's hotkey */
#define MOCK_CHORD_BUTTONS 0xF3FFu /* XInput's buttons; 0x0400 and 0x0800 are none */

typedef struct MockEvent {
  GraceUiEvent event; /* its fields; frame and file unused */
  char* frame;        /* a protocol event's frame, owned */
  uint64_t frame_length;
} MockEvent;

typedef struct MockMod {
  GraceUiConsumer handle;
  uint32_t connected;
  uint32_t abi_minor;
  char id[GRACEUI_ID_MAX + 1];
  uint32_t registered_pages;
  uint32_t game_view;     /* its space has the game's view (open_page's check, ABI 1.20) */
  char* pages;            /* its page data as registered, for open_page's check; freed with its queue */
  uint64_t pages_length;
  uint32_t window_closed; /* its registration window: closed by its first submit or set_on_present */
  uint32_t textures;
  uint64_t texture_bytes;
  uint32_t faces;
  uint32_t panels;
  uint32_t hotkeys;
  uint32_t present_hooks;
  uint32_t world;         /* its claims as a world-state provider */
  uint32_t picture_place; /* show_picture gave it a place (ABI 1.23, D434): one of MOCK_SHOWN_MAX, until it goes */
  char picture_key[65];   /* the picture drawn in it, or empty */
  uint32_t pictures_off;  /* the player's Pictures switch, as the test set it */
  uint32_t taps_allowed;  /* the player's switch for the game's lists (ABI 1.29, D530), likewise */
  uint32_t names_goods;   /* it named "tap-goods" as it connected (ABI 1.33, D556) */
  uint32_t goods_allowed; /* the player's switch for buying and selling, likewise */
  uint32_t names_talk;    /* it named the cap "tap-talk" (ABI 1.30, D542) */
  uint64_t pointer_list;  /* the panel whose list the mouse reaches beside its holder (ABI 1.31, D549); 0 for none */
  MockEvent queue[MOCK_QUEUE_MAX];
  uint32_t queued;
} MockMod;

#define MOCK_SHOWN_MAX 4u /* mods that show a picture at once */
#define MOCK_PICTURE_TEXTURE 0x4D4F434B00000000ull /* its texture ids, apart from register_texture's */

typedef struct MockHotkey {
  GraceUiConsumer owner; /* 0 once its mod disconnected */
  char action[33];
  uint32_t key;
  uint32_t modifiers;
  uint32_t pad_chord;
  uint32_t bound;   /* GRACEUI_HOTKEY_*_BOUND */
  uint32_t enabled;
  char opens[65];   /* a page key's page (ABI 1.13, D306), or empty */
} MockHotkey;

typedef struct MockPanel {
  GraceUiConsumer owner; /* 0 once its mod disconnected */
  GraceUiPanelDesc desc;
  uint32_t shown;
  GraceUiPresentHook hook; /* its on_present callback, if set */
  /* A window's (ABI 1.16, G46): made by create_window, opened by open_window, in the mock's desktop. */
  uint32_t window;
  uint32_t window_flags;
  char key[GRACEUI_MOCK_WINDOW_KEY_MAX + 1];
  uint32_t open;
  uint64_t raised; /* when it last came to the front: the focus goes to the newest open one after a close */
  float min_width;
  float min_height;
  float max_width;
  float max_height;
  /* ABI 1.27 (G54): where it stands in the world, and its newest frame's number; and its list, owned. */
  uint32_t placed;
  uint64_t newest_frame;
  GraceUiPlace place;
  GraceUiCapsule front[GRACEUI_FRONT_MAX]; /* what stands before it (ABI 1.32, D551), which place.front points at */
  char* list;
} MockPanel;

typedef struct MockReply {
  GraceUiConsumer owner;
  uint32_t answered;
  char* frame; /* the result it was answered with, owned */
  /* A tile request's (ABI 1.12, D298): the length its kind takes; its answer's status and bytes, owned; and whether the
   * test let it time out. */
  uint32_t tile;
  uint64_t tile_length;
  uint32_t timed_out;
  uint32_t tile_status;
  uint8_t* tile_bytes;
  uint64_t tile_bytes_length;
  /* A file it was answered with (ABI 1.24, D464): its name and bytes, owned. */
  char* file_name;
  uint8_t* file_bytes;
  uint64_t file_length;
} MockReply;

#define MOCK_PICTURE_KEY_MAX 64u
#define MOCK_CAPTURES_MAX 64u
#define MOCK_PICTURES_MAX 256u

typedef struct MockCapture {
  GraceUiConsumer owner;
  uint64_t ticket;
  char key[MOCK_PICTURE_KEY_MAX + 1];
  uint32_t bytes; /* GRACEUI_CAPTURE_BYTES (ABI 1.18, D373) */
  uint32_t side;  /* its longer side, as asked */
  uint32_t panel; /* GRACEUI_CAPTURE_PANEL (ABI 1.23, D434) */
} MockCapture;

/* A bytes capture's JPEG, held until its mod takes it (ABI 1.18, D373). */
typedef struct MockHeld {
  GraceUiConsumer owner;
  uint64_t ticket;
  uint8_t* bytes;
  uint64_t length;
} MockHeld;

typedef struct MockPicture {
  GraceUiConsumer owner;
  char key[MOCK_PICTURE_KEY_MAX + 1];
  uint32_t width;
  uint32_t height;
  uint32_t panel; /* kept for the mod's own panels too (ABI 1.23, D434) */
} MockPicture;

typedef struct MockCall {
  GraceUiMockCall call; /* as graceui_mock_call gives it */
  char* text;           /* the copy call.text points to, owned */
} MockCall;

static struct {
  uint32_t ready;
  GraceUiApi1 table;
  uint32_t version;
  uint32_t minor;
  char caps[MOCK_CAPS_MAX];
  uint32_t caps_set; /* the test named the caps: set_minor leaves them */
  uint32_t inactive;
  GraceUiStatus fail_next[GRACEUI_MOCK_SLOTS];
  uint32_t failing[GRACEUI_MOCK_SLOTS];
  uint32_t input_answer;
  uint32_t input_why;
  char input_holder_name[40];
  GraceUiConsumer holder;
  uint64_t holder_panel;
  uint64_t tap_ticket;     /* the tap under way (ABI 1.29, D530), 0 for none */
  uint64_t taps_taken;
  GraceUiConsumer tap_owner;
  uint32_t tap_action;
  uint32_t tap_pressed;    /* its key */
  GraceUiConsumer press_owner; /* whose list's button the player pressed, while it goes for a page of goods (D556) */
  uint32_t press_choices;      /* and how many choices it still goes for */
  uint32_t player_key;     /* the test's word: the player holds a key */
  GraceUiConsumer held_back; /* whose hold_back_player stands */
  uint32_t holder_modal;   /* it asked as GRACEUI_HOLDER_MODAL */
  uint32_t holder_wants;   /* what it takes now: request_input's wants, then set_input_wants' (ABI 1.19) */
  uint32_t pointer_shape;  /* set_pointer_shape's, GRACEUI_POINTER_ARROW at each grant (ABI 1.19) */
  uint32_t menu_open;      /* open_page granted (ABI 1.20): GraceUI's menu open on menu_page */
  char menu_page[65];
  uint32_t serve_only;     /* as after GraceUI_ServeOnly (ABI 1.22, D408) */
  GraceUiBrowserView view; /* what browser_view answers, its size aside */
  uint32_t pointer_at;     /* 1 if the grant named where its pointer starts (GRACEUI_INPUT_POINTER_AT) */
  float pointer_x;
  float pointer_y;
  uint32_t desktop;   /* GraceUI's desktop, the menu's holder, is open (G46) */
  uint64_t focus;     /* the window with the focus, 0 for the menu */
  uint64_t raises;
  uint32_t holder_events;
  uint32_t may_look;  /* the grant named GRACEUI_INPUT_LOOK (ABI 1.30, D540) */
  uint32_t looking;   /* the test's word: the player turns the camera */
  uint32_t in_present;
  uint32_t warmed_up;
  GraceUiGlyphTable glyphs;
  GraceUiGlyphTable smaller[3]; /* a face's smaller sizes (ABI 1.31, D548): `glyphs` in proportion, and what it points to */
  GraceUiGlyph* smaller_glyphs[3];
  GraceUiPair* smaller_pairs[3];
  MockMod mods[GRACEUI_MODS_MAX];
  uint32_t mod_count;
  MockCapture captures[MOCK_CAPTURES_MAX]; /* waiting until the test ends them (ABI 1.17, D369) */
  uint32_t capture_count;
  uint64_t next_ticket;
  MockPicture pictures[MOCK_PICTURES_MAX]; /* the store: keys alone */
  uint32_t picture_count;
  MockHeld held[MOCK_CAPTURES_MAX]; /* bytes captures' JPEGs, until taken (ABI 1.18, D373) */
  uint32_t held_count;
  MockHotkey hotkeys[MOCK_HOTKEY_IDS];
  uint32_t hotkey_count;
  MockPanel panels[MOCK_PANEL_IDS];
  uint32_t panel_count;
  uint32_t textures;
  uint64_t texture_bytes;
  uint32_t face_count;
  uint32_t face_flags[GRACEUI_FACES_ALL_MODS];
  uint32_t spaces;
  uint32_t present_hooks;
  MockReply replies[MOCK_REPLIES_MAX];
  uint32_t reply_count;
  MockCall* chunks[MOCK_CHUNKS_MAX]; /* calls in chunks, so that a call's address holds until reset */
  size_t call_count;
} g;

/* Each cap, with the ABI minor that brought it, for a table cut to an older minor. The mock has no wake event, so its
 * cap is named only when a test names it. */
static const struct {
  const char* name;
  uint32_t minor;
} kCaps[] = {
    {GRACEUI_CAP_NOTICES, 0},         {GRACEUI_CAP_PANELS, 0},          {GRACEUI_CAP_TEXTURES, 0},
    {GRACEUI_CAP_FACES, 0},           {GRACEUI_CAP_INPUT, 0},           {GRACEUI_CAP_WORLD_STATE, 0},
    {GRACEUI_CAP_HOTKEYS, 0},         {GRACEUI_CAP_PAGES, 0},           {GRACEUI_CAP_HOLDER_EVENTS, 1},
    {GRACEUI_CAP_DISPLAY, 2},         {GRACEUI_CAP_PAD_CHORDS, 3},      {GRACEUI_CAP_HOTKEY_BINDINGS, 4},
    {GRACEUI_CAP_HOTKEY_BY, 7},       {GRACEUI_CAP_ON_PRESENT, 8},      {GRACEUI_CAP_PLAIN_TEXT, 9},
    {GRACEUI_CAP_PAD_KEYBOARD, 10},   {GRACEUI_CAP_HOTKEY_PAUSE, 11},   {GRACEUI_CAP_TILES, 12},
    {GRACEUI_CAP_PAGE_KEYS, 13},      {GRACEUI_CAP_LOG, 14},            {GRACEUI_CAP_PANEL_BOUNDS, 15},
    {GRACEUI_CAP_WINDOWS, 16},        {GRACEUI_CAP_PICTURES, 17},       {GRACEUI_CAP_PICTURE_BYTES, 18},
    {GRACEUI_CAP_POINTER, 19},
    {GRACEUI_CAP_OPEN_PAGE, 20},      {GRACEUI_CAP_NOTICE_KEYS, 21},     {GRACEUI_CAP_BROWSER_VIEW, 22},
    {GRACEUI_CAP_PANEL_PICTURE, 23},  {GRACEUI_CAP_FILES, 24},          {GRACEUI_CAP_FACE_EDGES, 25},
    {GRACEUI_CAP_GLYPH_PAIRS, 26},    {GRACEUI_CAP_WORLD_PANELS, 27},     {GRACEUI_CAP_LIST_PANELS, 27},
    {GRACEUI_CAP_HOTKEY_RELEASE, 27}, {GRACEUI_CAP_LIST_PICTURES, 28},
    {GRACEUI_CAP_LIST_TAPS, 29},      {GRACEUI_CAP_WORLD_OBJECT, 30},   {GRACEUI_CAP_INPUT_LOOK, 30},
    {GRACEUI_CAP_LIST_PRESS, 30},     {GRACEUI_CAP_TAP_TALK, 30},       {GRACEUI_CAP_LIST_APART, 31},
    {GRACEUI_CAP_FACE_SIZES, 31},     {GRACEUI_CAP_POINTER_LIST, 31},   {GRACEUI_CAP_WORLD_FRONT, 32},
    {GRACEUI_CAP_TAP_GOODS, 33},
};

/* The GraceUI that brought each ABI minor, the version an older table answers (graceui.h's GRACEUI_ABI1_MINOR). */
static const uint32_t kVersionOfMinor[] = {
    GRACEUI_VERSION_PACK(0, 2, 0),  GRACEUI_VERSION_PACK(0, 2, 1),  GRACEUI_VERSION_PACK(0, 2, 2),
    GRACEUI_VERSION_PACK(0, 2, 14), GRACEUI_VERSION_PACK(0, 2, 16), GRACEUI_VERSION_PACK(0, 2, 17),
    GRACEUI_VERSION_PACK(0, 2, 26), GRACEUI_VERSION_PACK(0, 2, 38), GRACEUI_VERSION_PACK(0, 2, 52),
    GRACEUI_VERSION_PACK(0, 2, 61), GRACEUI_VERSION_PACK(0, 2, 69), GRACEUI_VERSION_PACK(0, 2, 72),
    GRACEUI_VERSION_PACK(0, 2, 83), GRACEUI_VERSION_PACK(0, 2, 87), GRACEUI_VERSION_PACK(0, 2, 100),
    GRACEUI_VERSION_PACK(0, 2, 126), GRACEUI_VERSION_PACK(0, 2, 129), GRACEUI_VERSION_PACK(0, 2, 136),
    GRACEUI_VERSION_PACK(0, 2, 138), GRACEUI_VERSION_PACK(0, 2, 139), GRACEUI_VERSION_PACK(0, 2, 140),
    GRACEUI_VERSION_PACK(0, 2, 147), GRACEUI_VERSION_PACK(0, 2, 152), GRACEUI_VERSION_PACK(0, 2, 161),
    GRACEUI_VERSION_PACK(0, 2, 171), GRACEUI_VERSION_PACK(0, 2, 181), GRACEUI_VERSION_PACK(0, 2, 182),
    GRACEUI_VERSION_PACK(0, 2, 194), GRACEUI_VERSION_PACK(0, 2, 195), GRACEUI_VERSION_PACK(0, 2, 198),
    GRACEUI_VERSION_PACK(0, 2, 201), GRACEUI_VERSION_PACK(0, 2, 203), GRACEUI_VERSION_PACK(0, 2, 204),
    GRACEUI_VERSION_PACK(0, 2, 206),
};
/* A minor added to graceui.h without its GraceUI here fails to compile. */
typedef char mock_minor_table_is_whole[sizeof kVersionOfMinor / sizeof kVersionOfMinor[0] == GRACEUI_ABI1_MINOR + 1u
                                           ? 1
                                           : -1];

static uint32_t default_version(void) {
#ifdef GRACEUI_MOCK_VERSION
  return GRACEUI_MOCK_VERSION;
#else
  return kVersionOfMinor[GRACEUI_ABI1_MINOR];
#endif
}

static void build_table(void);
static void queue_ended(GraceUiConsumer consumer, uint32_t why);

/* ---- Recording. */

static char* copy_text(const char* text, uint64_t length) {
  char* out = malloc((size_t)length + 1);
  if (out == NULL) {
    abort(); /* a test's mock out of memory: nothing sensible to answer */
  }
  if (length != 0 && text != NULL) {
    memcpy(out, text, (size_t)length);
  }
  out[length] = '\0';
  return out;
}

/* A call's text length to keep, if it is within `most` bytes: never read past what a slot would take, whatever length
 * it was told. */
static uint64_t within(const char* text, uint64_t length, uint64_t most) {
  return text != NULL && length <= most ? length : 0;
}

static GraceUiStatus record(uint32_t slot, GraceUiStatus status, GraceUiConsumer consumer, uint64_t id, uint64_t value,
                            const char* text, uint64_t text_length) {
  MockCall* made;
  size_t chunk = g.call_count / MOCK_CALLS_PER_CHUNK;
  if (chunk == MOCK_CHUNKS_MAX) {
    abort(); /* a test that never resets its mock */
  }
  if (g.chunks[chunk] == NULL) {
    g.chunks[chunk] = calloc(MOCK_CALLS_PER_CHUNK, sizeof(MockCall));
    if (g.chunks[chunk] == NULL) {
      abort();
    }
  }
  made = &g.chunks[chunk][g.call_count % MOCK_CALLS_PER_CHUNK];
  ++g.call_count;
  made->call.slot = slot;
  made->call.status = status;
  made->call.consumer = consumer;
  made->call.id = id;
  made->call.value = value;
  made->call.text_length = text != NULL ? text_length : 0;
  made->text = copy_text(text, made->call.text_length);
  made->call.text = made->text;
  return status;
}

static void ensure_ready(void) {
  if (!g.ready) {
    graceui_mock_reset();
  }
}

/* The slot's failure the test asked for, once: 1 with *status set. */
static int failing(uint32_t slot, GraceUiStatus* status) {
  if (slot < GRACEUI_MOCK_SLOTS && g.failing[slot]) {
    g.failing[slot] = 0;
    *status = g.fail_next[slot];
    return 1;
  }
  return 0;
}

static MockMod* mod_of(GraceUiConsumer consumer) {
  uint32_t i;
  for (i = 0; i < g.mod_count; ++i) {
    if (g.mods[i].handle == consumer && g.mods[i].connected) {
      return &g.mods[i];
    }
  }
  return NULL;
}

/* The common gate of a slot that names a mod, as GraceUI's: refused from inside an on_present callback, not connected
 * for an unknown handle, inactive in the notice-only mode unless the slot still works there. GRACEUI_OK to go on. */
/* The slots that work where there is no game (ABI 1.22, D408). */
static int serves(uint32_t slot) {
  switch (slot) {
    case GRACEUI_MOCK_DISCONNECT:
    case GRACEUI_MOCK_REGISTER_PAGES:
    case GRACEUI_MOCK_PUBLISH:
    case GRACEUI_MOCK_POLL:
    case GRACEUI_MOCK_ANSWER:
    case GRACEUI_MOCK_SET_WORLD_STATE:
    case GRACEUI_MOCK_LOG:
    case GRACEUI_MOCK_WAKE_EVENT:
    case GRACEUI_MOCK_ANSWER_TILE:
    case GRACEUI_MOCK_FORGET_PICTURES:
    case GRACEUI_MOCK_BROWSER_VIEW:
    case GRACEUI_MOCK_STOP_SERVING:
      return 1;
    default:
      return 0;
  }
}

static GraceUiStatus gate(uint32_t slot, GraceUiConsumer consumer, MockMod** mod, int works_inactive) {
  GraceUiStatus status;
  ensure_ready();
  *mod = mod_of(consumer);
  if (failing(slot, &status)) {
    return status;
  }
  if (g.in_present) {
    return GRACEUI_REFUSED; /* no slot from inside a callback (D259) */
  }
  if (*mod == NULL) {
    return GRACEUI_NOT_CONNECTED;
  }
  if (g.inactive != 0 && !works_inactive) {
    return GRACEUI_INACTIVE;
  }
  if (g.serve_only && !serves(slot)) {
    return GRACEUI_INACTIVE; /* no game to draw over or to take input from (D408) */
  }
  return GRACEUI_OK;
}

static int fits(uint32_t given, size_t first) {
  return given >= first;
}

/* 1 if `text` is a page id: 1 to 64 of a-z, 0-9, '.', '_', '-' and '/' (the protocol's ids). */
static int valid_page_id(const char* text, uint64_t length) {
  uint64_t i;
  if (text == NULL || length == 0 || length > 64) {
    return 0;
  }
  for (i = 0; i < length; ++i) {
    const char c = text[i];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-' || c == '/')) {
      return 0;
    }
  }
  return 1;
}

/* 1 if `text` is `least` to `most` of a-z, 0-9 and '-': a mod's id (3 to 32) or a hotkey's action (1 to 32). */
static int valid_name(const char* text, uint64_t length, uint64_t least, uint64_t most) {
  uint64_t i;
  if (text == NULL || length < least || length > most) {
    return 0;
  }
  for (i = 0; i < length; ++i) {
    char c = text[i];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-')) {
      return 0;
    }
  }
  return 1;
}

/* The holder ends: its mod told once, with why, if it asked for its holder's events (0: its mod is gone). */
/* Whether `words`, names separated by spaces, hold `name`. */
static int names_word(const char* words, uint64_t length, const char* name) {
  const size_t wanted = strlen(name);
  uint64_t at = 0;
  while (words != NULL && at < length) {
    uint64_t end = at;
    while (end < length && words[end] != ' ') ++end;
    if (end - at == wanted && memcmp(words + at, name, wanted) == 0) return 1;
    at = end + 1;
  }
  return 0;
}

static void end_holder(uint32_t why) {
  GraceUiConsumer holder = g.holder;
  uint32_t events = g.holder_events;
  g.holder = 0;
  g.holder_panel = 0;
  g.holder_events = 0;
  g.holder_wants = 0;
  g.pointer_shape = GRACEUI_POINTER_ARROW;
  g.pointer_at = 0;
  g.may_look = 0;
  g.looking = 0; /* a turning of the camera ends with it, told by the end alone (D540) */
  if (holder != 0 && events && why != 0) {
    queue_ended(holder, why);
  }
}

/* ---- The desktop (ABI 1.16, G46): its windows' events for their mods, as GraceUI's desktop sends them. */

static MockEvent* queue_slot(GraceUiConsumer consumer);

static void queue_window(const MockPanel* panel, uint64_t panel_id, uint32_t what, uint32_t why) {
  MockEvent* slot = queue_slot(panel->owner);
  if (slot != NULL) {
    slot->event.kind = GRACEUI_EVENT_WINDOW;
    slot->event.panel_id = panel_id;
    slot->event.window_event = what;
    slot->event.window_why = what == GRACEUI_WINDOW_CLOSED ? why : 0;
    slot->event.window_width = what == GRACEUI_WINDOW_OPENED || what == GRACEUI_WINDOW_RESIZED ? panel->desc.width : 0;
    slot->event.window_height =
        what == GRACEUI_WINDOW_OPENED || what == GRACEUI_WINDOW_RESIZED ? panel->desc.height : 0;
  }
}

/* The focus moves to window `panel_id` (0: the menu): the one that had it hears unfocused, the new one focused. */
static void focus_window(uint64_t panel_id) {
  if (g.focus == panel_id) {
    return;
  }
  if (g.focus != 0 && g.panels[g.focus - 1].owner != 0 && g.panels[g.focus - 1].open) {
    queue_window(&g.panels[g.focus - 1], g.focus, GRACEUI_WINDOW_UNFOCUSED, 0);
  }
  g.focus = panel_id;
  if (panel_id != 0) {
    g.panels[panel_id - 1].raised = ++g.raises;
    queue_window(&g.panels[panel_id - 1], panel_id, GRACEUI_WINDOW_FOCUSED, 0);
  }
}

/* The newest open window, which takes the focus after a close; 0 for none (the menu). */
static uint64_t front_window(void) {
  uint64_t best = 0;
  uint32_t i;
  for (i = 0; i < g.panel_count; ++i) {
    if (g.panels[i].owner != 0 && g.panels[i].window && g.panels[i].open &&
        (best == 0 || g.panels[i].raised > g.panels[best - 1].raised)) {
      best = i + 1;
    }
  }
  return best;
}

/* Window `panel_id` closes, its mod told why (`tell` 0: its mod is gone), and the focus goes to the front window. */
static void close_window(uint64_t panel_id, uint32_t why, int tell) {
  MockPanel* panel = &g.panels[panel_id - 1];
  if (!panel->open) {
    return;
  }
  panel->open = 0;
  panel->shown = 0;
  if (tell) {
    queue_window(panel, panel_id, GRACEUI_WINDOW_CLOSED, why);
  }
  if (g.focus == panel_id) {
    g.focus = 0; /* closed, not unfocused */
    focus_window(front_window());
  }
}

/* The desktop closes (the menu key, the player's exit, danger, loading): every window closes, each mod told why. */
static void close_desktop(uint32_t why) {
  uint32_t i;
  g.menu_open = 0; /* the menu, the desktop's ground, closes with it */
  if (!g.desktop) {
    return;
  }
  g.focus = 0;
  for (i = 0; i < g.panel_count; ++i) {
    if (g.panels[i].owner != 0 && g.panels[i].window && g.panels[i].open) {
      close_window(i + 1, why, 1);
    }
  }
  g.focus = 0;
  g.desktop = 0;
}

static uint32_t world_flags(void) {
  uint32_t flags = 0;
  uint32_t i;
  for (i = 0; i < g.mod_count; ++i) {
    if (g.mods[i].connected) {
      flags |= g.mods[i].world;
    }
  }
  return flags;
}

/* ---- The slots. */

static int has_cap_named(const char* name, uint64_t length) {
  const char* at = g.caps;
  if (name == NULL || length == 0) {
    return 0;
  }
  while (*at != '\0') {
    const char* end = at;
    while (*end != '\0' && *end != ' ') {
      ++end;
    }
    if ((uint64_t)(end - at) == length && memcmp(at, name, (size_t)length) == 0) {
      return 1;
    }
    at = *end == ' ' ? end + 1 : end;
  }
  return 0;
}

static uint32_t mock_has_cap(const char* name, uint64_t name_length) {
  uint32_t has;
  ensure_ready();
  has = (uint32_t)has_cap_named(name, name_length);
  if (has && g.serve_only) {
    static const char* const kServed[] = {GRACEUI_CAP_PAGES, GRACEUI_CAP_TILES, GRACEUI_CAP_WORLD_STATE,
                                          GRACEUI_CAP_WAKE,  GRACEUI_CAP_LOG,   GRACEUI_CAP_BROWSER_VIEW,
                                          GRACEUI_CAP_FILES};
    size_t i;
    has = 0;
    for (i = 0; i < sizeof kServed / sizeof kServed[0]; ++i) {
      has |= strlen(kServed[i]) == name_length && memcmp(kServed[i], name, (size_t)name_length) == 0 ? 1u : 0u;
    }
  }
  record(GRACEUI_MOCK_HAS_CAP, has, 0, 0, has, name, within(name, name_length, GRACEUI_CAPS_MAX));
  return has;
}

static GraceUiStatus mock_connect(const GraceUiConnectRequest* request, GraceUiConnectAnswer* answer) {
  GraceUiConnectAnswer out;
  GraceUiStatus status;
  uint32_t i;
  ensure_ready();
  memset(&out, 0, sizeof out);
  out.graceui_version = g.version;
  out.abi_minor = g.minor;
  if (answer == NULL || !fits(answer->size, offsetof(GraceUiConnectAnswer, ui_scale))) {
    return record(GRACEUI_MOCK_CONNECT, GRACEUI_REFUSED, 0, 0, 0, NULL, 0); /* nowhere to say why */
  }
  if (failing(GRACEUI_MOCK_CONNECT, &status)) {
    out.status = status;
  } else if (g.in_present || request == NULL || !fits(request->size, sizeof(GraceUiConnectRequest))) {
    out.status = GRACEUI_REFUSED;
    out.reason = GRACEUI_REFUSED_ARGUMENT;
  } else if (!valid_name(request->id, request->id_length, 3, GRACEUI_ID_MAX)) {
    out.status = GRACEUI_REFUSED;
    out.reason = GRACEUI_REFUSED_ID;
  } else if (request->name == NULL || request->name_length == 0 || request->name_length > GRACEUI_NAME_MAX) {
    out.status = GRACEUI_REFUSED;
    out.reason = GRACEUI_REFUSED_NAME;
  } else if (request->caps_length > GRACEUI_CAPS_MAX || (request->caps_length != 0 && request->caps == NULL)) {
    out.status = GRACEUI_REFUSED;
    out.reason = GRACEUI_REFUSED_CAPS;
  } else if (request->floor > g.version) {
    out.status = GRACEUI_TOO_OLD;
    out.floor = request->floor;
  } else {
    out.status = GRACEUI_OK;
    for (i = 0; i < g.mod_count; ++i) {
      if (g.mods[i].connected && strlen(g.mods[i].id) == request->id_length &&
          memcmp(g.mods[i].id, request->id, (size_t)request->id_length) == 0) {
        out.status = GRACEUI_DUPLICATE_ID;
      }
    }
    if (out.status == GRACEUI_OK && g.mod_count == GRACEUI_MODS_MAX) {
      out.status = GRACEUI_REFUSED;
      out.reason = GRACEUI_REFUSED_TOO_MANY;
    }
    if (out.status == GRACEUI_OK) {
      MockMod* mod = &g.mods[g.mod_count++];
      memset(mod, 0, sizeof *mod);
      mod->handle = g.mod_count; /* 1, 2, ...: never 0, never reused within a test */
      mod->connected = 1;
      mod->abi_minor = request->abi_minor;
      memcpy(mod->id, request->id, (size_t)request->id_length);
      mod->names_talk = (uint32_t)names_word(request->caps, request->caps_length, GRACEUI_CAP_TAP_TALK);
      mod->names_goods = (uint32_t)names_word(request->caps, request->caps_length, GRACEUI_CAP_TAP_GOODS);
      out.consumer = mod->handle;
      if (g.inactive != 0) {
        out.status = GRACEUI_INACTIVE;
        out.reason = g.inactive;
      }
      out.ui_scale = 1.0f;
      out.ui_scale_default = 1.0f;
      out.display_width = 1920;
      out.display_height = 1080;
    }
  }
  out.size = answer->size;
  memcpy(answer, &out, answer->size < sizeof out ? answer->size : sizeof out);
  return record(GRACEUI_MOCK_CONNECT, out.status, out.consumer, 0, request != NULL ? request->abi_minor : 0,
                request != NULL ? request->id : NULL,
                request != NULL ? within(request->id, request->id_length, GRACEUI_ID_MAX) : 0);
}

static void drop_queue(MockMod* mod) {
  uint32_t i;
  for (i = 0; i < mod->queued; ++i) {
    free(mod->queue[i].frame);
  }
  mod->queued = 0;
  free(mod->pages);
  mod->pages = NULL;
  mod->pages_length = 0;
}

static GraceUiStatus mock_disconnect(GraceUiConsumer consumer) {
  MockMod* mod;
  uint32_t i;
  GraceUiStatus status = gate(GRACEUI_MOCK_DISCONNECT, consumer, &mod, 1);
  if (status == GRACEUI_OK) {
    if (g.holder == consumer) {
      end_holder(0); /* its mod gone: nothing to tell */
    }
    if (g.tap_owner == consumer) {
      g.tap_ticket = 0;
    }
    if (g.held_back == consumer) {
      g.held_back = 0;
    }
    drop_queue(mod);
    mod->connected = 0;
    i = 0;
    while (i < g.capture_count) { /* its captures waiting are dropped, untold (D369) */
      if (g.captures[i].owner == consumer) {
        memmove(&g.captures[i], &g.captures[i + 1], (g.capture_count - i - 1) * sizeof g.captures[0]);
        --g.capture_count;
      } else {
        ++i;
      }
    }
    i = 0;
    while (i < g.held_count) { /* its bytes not taken, let go (D373) */
      if (g.held[i].owner == consumer) {
        free(g.held[i].bytes);
        memmove(&g.held[i], &g.held[i + 1], (g.held_count - i - 1) * sizeof g.held[0]);
        --g.held_count;
      } else {
        ++i;
      }
    }
    if (mod->registered_pages) {
      --g.spaces;
    }
    g.textures -= mod->textures;
    g.texture_bytes -= mod->texture_bytes;
    g.present_hooks -= mod->present_hooks;
    for (i = 0; i < g.panel_count; ++i) {
      if (g.panels[i].owner == consumer) {
        if (g.panels[i].window) {
          close_window(i + 1, 0, 0); /* its windows leave the desktop, untold */
        }
        memset(&g.panels[i], 0, sizeof g.panels[i]);
      }
    }
    for (i = 0; i < g.hotkey_count; ++i) {
      if (g.hotkeys[i].owner == consumer) {
        memset(&g.hotkeys[i], 0, sizeof g.hotkeys[i]); /* its defaults free for the next mod */
      }
    }
  }
  return record(GRACEUI_MOCK_DISCONNECT, status, consumer, 0, 0, NULL, 0);
}

static GraceUiStatus mock_register_pages(GraceUiConsumer consumer, const GraceUiSpaceDesc* space) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_REGISTER_PAGES, consumer, &mod, 0);
  if (status == GRACEUI_OK) {
    if (space == NULL || !fits(space->size, sizeof(GraceUiSpaceDesc)) || space->pages == NULL ||
        space->pages_length == 0 || space->pages_length > MOCK_PAGES_MAX || space->settings == NULL ||
        space->settings_length == 0 || space->settings_length > MOCK_PAGES_MAX ||
        (space->views & (GRACEUI_VIEW_GAME | GRACEUI_VIEW_BROWSER)) == 0 ||
        (space->views & ~(uint32_t)(GRACEUI_VIEW_GAME | GRACEUI_VIEW_BROWSER)) != 0) {
      status = GRACEUI_REFUSED;
    } else if (mod->registered_pages) {
      status = GRACEUI_DUPLICATE_ID;
    } else if (g.spaces == MOCK_SPACES_MAX) {
      status = GRACEUI_FULL;
    } else {
      mod->registered_pages = 1;
      mod->game_view = (space->views & GRACEUI_VIEW_GAME) != 0;
      mod->pages = malloc((size_t)space->pages_length);
      if (mod->pages != NULL) {
        memcpy(mod->pages, space->pages, (size_t)space->pages_length);
        mod->pages_length = space->pages_length;
      }
      ++g.spaces;
    }
  }
  return record(GRACEUI_MOCK_REGISTER_PAGES, status, consumer, space != NULL ? space->views : 0, 0,
                status == GRACEUI_OK ? space->pages : NULL, status == GRACEUI_OK ? space->pages_length : 0);
}

static GraceUiStatus mock_publish(GraceUiConsumer consumer, const char* frame, uint64_t frame_length) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_PUBLISH, consumer, &mod, 0);
  if (status == GRACEUI_OK) {
    if (!mod->registered_pages) {
      status = GRACEUI_NOT_YET;
    } else if (frame == NULL || frame_length == 0 || frame_length > GRACEUI_FRAME_TO_PAGE_MAX) {
      status = GRACEUI_REFUSED;
    }
  }
  return record(GRACEUI_MOCK_PUBLISH, status, consumer, 0, 0, frame,
                within(frame, frame_length, GRACEUI_FRAME_TO_PAGE_MAX));
}

/* An event's class, in the order GraceUI's poll gives them: a holder's, then the display, then hotkeys, then a space's
 * frames (src/grace-host/surfaces.cpp). */
static int class_of(uint32_t kind) {
  switch (kind) {
    case GRACEUI_EVENT_DISPLAY: return 1;
    case GRACEUI_EVENT_HOTKEY:
    case GRACEUI_EVENT_HOTKEY_CHANGED:
    case GRACEUI_EVENT_TAP:
    case GRACEUI_EVENT_HOTKEY_RELEASED: return 2;
    case GRACEUI_EVENT_WATCHED:
    case GRACEUI_EVENT_UNWATCHED:
    case GRACEUI_EVENT_COMMAND:
    case GRACEUI_EVENT_TILE: return 3;
    default: return 0;
  }
}

/* Whether an event the mod's poll handed can hold a kind (graceui.h's GraceUiEvent), and whether the mod is new enough
 * for it. */
static int holds(const MockMod* mod, const GraceUiEvent* event, const GraceUiEvent* queued) {
  const uint32_t kind = queued->kind;
  if (kind == GRACEUI_EVENT_CAPTURED) {
    /* a capture's end (ABI 1.17): never to a smaller event; a bytes capture's length (1.18) as far as it reaches */
    return fits(event->size, offsetof(GraceUiEvent, picture_bytes));
  }
  if (kind == GRACEUI_EVENT_PICTURE) {
    return fits(event->size, offsetof(GraceUiEvent, list_event)); /* show_picture's (ABI 1.23): never to a smaller */
  }
  if (kind == GRACEUI_EVENT_TAP) {
    return mod->abi_minor >= 29 && fits(event->size, sizeof(GraceUiEvent)); /* a tap's end (ABI 1.29) */
  }
  if (kind == GRACEUI_EVENT_LOOK) {
    return mod->abi_minor >= 30 && fits(event->size, offsetof(GraceUiEvent, display_width)); /* ABI 1.30 */
  }
  if (kind == GRACEUI_EVENT_LIST) {
    return fits(event->size, sizeof(GraceUiEvent)); /* a list's (ABI 1.27): never to a smaller event */
  }
  if (kind == GRACEUI_EVENT_WINDOW || queued->panel_id != 0) {
    return fits(event->size, offsetof(GraceUiEvent, ticket)); /* a window's (ABI 1.16): never to a smaller event */
  }
  switch (class_of(kind)) {
    case 0: return fits(event->size, offsetof(GraceUiEvent, display_width)); /* ABI 1.1 */
    case 1: return fits(event->size, offsetof(GraceUiEvent, file));          /* ABI 1.2 */
    case 2: return kind == GRACEUI_EVENT_HOTKEY || mod->abi_minor >= (kind == GRACEUI_EVENT_HOTKEY_RELEASED ? 27u : 4u);
    default: return fits(event->size, offsetof(GraceUiEvent, key));          /* GraceUI 0.2 */
  }
}

static GraceUiStatus mock_poll(GraceUiConsumer consumer, GraceUiEvent* event) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_POLL, consumer, &mod, 0);
  uint32_t kind = GRACEUI_EVENT_NONE;
  if (status == GRACEUI_OK && (event == NULL || !fits(event->size, offsetof(GraceUiEvent, reply)))) {
    status = GRACEUI_REFUSED;
  }
  if (status == GRACEUI_OK) {
    GraceUiEvent out;
    uint32_t size = event->size < sizeof out ? event->size : (uint32_t)sizeof out;
    uint32_t chosen = MOCK_QUEUE_MAX;
    uint32_t i;
    int cls;
    memset(&out, 0, sizeof out);
    memcpy(&out, event, size); /* the mod's own buffers and sizes, kept */
    out.kind = GRACEUI_EVENT_NONE;
    for (cls = 0; cls < 4 && chosen == MOCK_QUEUE_MAX; ++cls) {
      for (i = 0; i < mod->queued; ++i) {
        if (class_of(mod->queue[i].event.kind) == cls && holds(mod, event, &mod->queue[i].event)) {
          chosen = i;
          break;
        }
      }
    }
    if (chosen != MOCK_QUEUE_MAX) {
      const MockEvent* next = &mod->queue[chosen];
      char* frame = out.frame;
      uint64_t capacity = out.frame_capacity;
      uint8_t* file = out.file;
      uint64_t file_capacity = out.file_capacity;
      uint32_t own_size = out.size;
      kind = next->event.kind;
      if (next->frame != NULL && (frame == NULL || capacity < next->frame_length)) {
        status = GRACEUI_FULL; /* kept for the next call, frame_length the size needed */
        out.kind = kind;
        out.frame_length = next->frame_length;
      } else {
        memcpy(&out, &next->event, sizeof out);
        out.size = own_size;
        out.frame = frame;
        out.frame_capacity = capacity;
        out.frame_length = 0;
        out.file = file;
        out.file_capacity = file_capacity;
        out.file_length = 0;
        if (next->frame != NULL) {
          memcpy(frame, next->frame, (size_t)next->frame_length);
          out.frame_length = next->frame_length;
        }
        if (g.minor < 7) {
          out.hotkey_by = 0; /* a GraceUI before ABI 1.7 writes nothing there */
        }
        free(next->frame);
        memmove(&mod->queue[chosen], &mod->queue[chosen + 1], (mod->queued - chosen - 1) * sizeof mod->queue[0]);
        --mod->queued;
      }
    }
    memcpy(event, &out, size);
  }
  return record(GRACEUI_MOCK_POLL, status, consumer, kind, 0, NULL, 0);
}

static GraceUiStatus mock_answer(GraceUiConsumer consumer, uint64_t reply, const char* frame, uint64_t frame_length) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_ANSWER, consumer, &mod, 0);
  if (status == GRACEUI_OK) {
    MockReply* known = reply >= 2 && reply - 2 < g.reply_count ? &g.replies[reply - 2] : NULL;
    if (known == NULL || known->owner != consumer || known->answered || known->tile || frame == NULL ||
        frame_length == 0 || frame_length > GRACEUI_FRAME_TO_PAGE_MAX) {
      status = GRACEUI_REFUSED;
    } else {
      known->answered = 1;
      known->frame = copy_text(frame, frame_length);
    }
  }
  return record(GRACEUI_MOCK_ANSWER, status, consumer, reply, 0, frame,
                within(frame, frame_length, GRACEUI_FRAME_TO_PAGE_MAX));
}

static GraceUiStatus mock_register_texture(GraceUiConsumer consumer, const GraceUiTextureDesc* texture,
                                           uint64_t* texture_id) {
  MockMod* mod;
  uint64_t id = 0;
  GraceUiStatus status = gate(GRACEUI_MOCK_REGISTER_TEXTURE, consumer, &mod, 0);
  if (status == GRACEUI_OK) {
    uint64_t bytes = texture != NULL ? (uint64_t)texture->width * texture->height * 4u : 0;
    if (texture == NULL || texture_id == NULL || !fits(texture->size, sizeof(GraceUiTextureDesc)) ||
        texture->format != GRACEUI_TEXTURE_RGBA8 || texture->pixels == NULL || texture->width == 0 ||
        texture->height == 0 || texture->width > GRACEUI_TEXTURE_SIDE_MAX ||
        texture->height > GRACEUI_TEXTURE_SIDE_MAX || texture->row_bytes < texture->width * 4u) {
      status = GRACEUI_REFUSED;
    } else if (mod->window_closed) {
      status = GRACEUI_TOO_LATE;
    } else if (mod->textures == GRACEUI_TEXTURES_PER_MOD || g.textures == GRACEUI_TEXTURES_MAX ||
               mod->texture_bytes + bytes > GRACEUI_TEXTURE_BYTES_PER_MOD ||
               g.texture_bytes + bytes > MOCK_TEXTURE_BYTES_ALL) {
      status = GRACEUI_FULL;
    } else {
      ++mod->textures;
      mod->texture_bytes += bytes;
      ++g.textures;
      g.texture_bytes += bytes;
      id = g.textures;
      *texture_id = id;
    }
  }
  return record(GRACEUI_MOCK_REGISTER_TEXTURE, status, consumer, id, 0, NULL, 0);
}

static GraceUiStatus mock_register_face(GraceUiConsumer consumer, const GraceUiFaceDesc* face, uint32_t* face_id) {
  MockMod* mod;
  uint32_t id = 0;
  GraceUiStatus status = gate(GRACEUI_MOCK_REGISTER_FACE, consumer, &mod, 0);
  if (status == GRACEUI_OK) {
    const uint32_t most = strcmp(mod->id, "eldennet") == 0 ? GRACEUI_FACES_ELDENNET : GRACEUI_FACES_PER_MOD;
    const uint32_t known = GRACEUI_FACE_SCALED | (g.minor >= 25 ? GRACEUI_FACE_EDGE : 0u) |
                           (g.minor >= 31 ? GRACEUI_FACE_SMALLER : 0u);
    const uint32_t flags = face != NULL && fits(face->size, sizeof(GraceUiFaceDesc)) ? face->flags : 0;
    if (face == NULL || face_id == NULL || !fits(face->size, offsetof(GraceUiFaceDesc, flags)) ||
        face->data == NULL || face->data_length == 0 || face->data_length > GRACEUI_FACE_BYTES_MAX ||
        face->pixel_height < 6 || face->pixel_height > 128 || face->range_count > GRACEUI_FACE_RANGES_MAX ||
        (face->range_count != 0 && face->ranges == NULL) || (flags & ~known) != 0) {
      status = GRACEUI_REFUSED;
    } else if (g.warmed_up) {
      status = GRACEUI_TOO_LATE; /* the shared atlas is baked once, at warm-up */
    } else if (mod->faces == most || g.face_count == GRACEUI_FACES_ALL_MODS) {
      status = GRACEUI_FULL;
    } else {
      ++mod->faces;
      g.face_flags[g.face_count] = flags;
      id = MOCK_FIRST_FACE + g.face_count++;
      *face_id = id;
    }
  }
  return record(GRACEUI_MOCK_REGISTER_FACE, status, consumer, id, 0, NULL, 0);
}

static GraceUiStatus mock_glyph_table(GraceUiConsumer consumer, uint32_t face_id, GraceUiGlyphTable* table) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_GLYPH_TABLE, consumer, &mod, 0);
  if (status == GRACEUI_OK) {
    const int edges = face_id == GRACEUI_FACE_EDGES_OF(face_id); /* its soft edges' table (ABI 1.25, D491) */
    const uint32_t step = edges ? 0 : face_id >> 28;              /* one of its smaller sizes' (ABI 1.31, D548) */
    const uint32_t of = edges ? face_id - GRACEUI_FACE_EDGES_OF(0u) : face_id & 0x0FFFFFFFu;
    if (table == NULL || !fits(table->size, offsetof(GraceUiGlyphTable, pair_count)) || of < MOCK_FIRST_FACE ||
        of >= MOCK_FIRST_FACE + g.face_count ||
        (edges && (g.face_flags[of - MOCK_FIRST_FACE] & GRACEUI_FACE_EDGE) == 0) || step > 3 ||
        (step != 0 && (g.face_flags[of - MOCK_FIRST_FACE] & GRACEUI_FACE_SMALLER) == 0)) {
      status = GRACEUI_REFUSED;
    } else if (!g.warmed_up) {
      status = GRACEUI_NOT_READY;
    } else {
      GraceUiGlyphTable out = step != 0 ? g.smaller[step - 1] : g.glyphs;
      out.size = table->size;
      out.face_id = face_id;
      if (g.minor < 26) {
        memcpy(table, &out, offsetof(GraceUiGlyphTable, pair_count)); /* it knows no pairs (ABI 1.26, D493) */
      } else {
        memcpy(table, &out, table->size < sizeof out ? table->size : sizeof out);
      }
    }
  }
  return record(GRACEUI_MOCK_GLYPH_TABLE, status, consumer, face_id, 0, NULL, 0);
}

static MockPanel* panel_of(GraceUiConsumer consumer, uint64_t panel_id) {
  return panel_id >= 1 && panel_id <= g.panel_count && consumer != 0 && g.panels[panel_id - 1].owner == consumer
             ? &g.panels[panel_id - 1]
             : NULL;
}

/* An offset as GraceUI takes it: finite (x - x is NaN for an infinity and for NaN), within 16384 pixels either way. */
static int panel_offset_valid(float value) {
  return value - value == 0.0f && value >= -16384.0f && value <= 16384.0f;
}

/* A panel's description as GraceUI takes it (grace-abi's valid_panel): a known layer, anchor and flags, finite offsets
 * within 16384 pixels (D352), a size of 1 to 16384 pixels. */
static int panel_desc_valid(const GraceUiPanelDesc* panel) {
  return panel != NULL && fits(panel->size, sizeof(GraceUiPanelDesc)) &&
         (panel->layer == GRACEUI_LAYER_HUD || panel->layer == GRACEUI_LAYER_PANEL ||
          panel->layer == GRACEUI_LAYER_MODAL) &&
         panel->anchor <= GRACEUI_ANCHOR_BOTTOM_RIGHT && (panel->flags & ~(uint32_t)GRACEUI_PANEL_TAKES_INPUT) == 0 &&
         panel->width >= 1.0f && panel->height >= 1.0f && panel->width <= 16384.0f && panel->height <= 16384.0f &&
         panel_offset_valid(panel->x) && panel_offset_valid(panel->y);
}

static GraceUiStatus mock_create_panel(GraceUiConsumer consumer, const GraceUiPanelDesc* panel, uint64_t* panel_id) {
  MockMod* mod;
  uint64_t id = 0;
  GraceUiStatus status = gate(GRACEUI_MOCK_CREATE_PANEL, consumer, &mod, 0);
  if (status == GRACEUI_OK) {
    if (panel_id == NULL || !panel_desc_valid(panel)) {
      status = GRACEUI_REFUSED;
    } else if (mod->panels == GRACEUI_PANELS_PER_MOD || g.panel_count == MOCK_PANEL_IDS) {
      status = GRACEUI_FULL;
    } else {
      uint32_t live = 0;
      uint32_t i;
      for (i = 0; i < g.panel_count; ++i) {
        live += g.panels[i].owner != 0;
      }
      if (live == GRACEUI_PANELS_MAX) {
        status = GRACEUI_FULL;
      } else {
        MockPanel* made = &g.panels[g.panel_count++];
        memset(made, 0, sizeof *made);
        made->owner = consumer;
        made->desc = *panel;
        ++mod->panels;
        id = g.panel_count;
        *panel_id = id;
      }
    }
  }
  return record(GRACEUI_MOCK_CREATE_PANEL, status, consumer, id, 0, NULL, 0);
}

/* set_panel_bounds (ABI 1.15, D350): the mod's panel moved or resized in place, its layer and flags its own. */
static GraceUiStatus mock_set_panel_bounds(GraceUiConsumer consumer, uint64_t panel_id,
                                           const GraceUiPanelDesc* bounds) {
  MockMod* mod;
  MockPanel* panel;
  GraceUiStatus status = gate(GRACEUI_MOCK_SET_PANEL_BOUNDS, consumer, &mod, 0);
  if (status == GRACEUI_OK) {
    panel = panel_of(consumer, panel_id);
    if (panel != NULL && panel->window) {
      /* A window's size and first place in GraceUI's area (G46): its layer and flags are GraceUI's. */
      GraceUiPanelDesc given;
      if (bounds == NULL || !fits(bounds->size, sizeof(GraceUiPanelDesc))) {
        status = GRACEUI_REFUSED;
      } else {
        given = *bounds;
        given.layer = GRACEUI_LAYER_PANEL;
        given.flags = 0;
        if (!panel_desc_valid(&given)) {
          status = GRACEUI_REFUSED;
        } else {
          const int resized = given.width != panel->desc.width || given.height != panel->desc.height;
          panel->desc.anchor = given.anchor;
          panel->desc.x = given.x;
          panel->desc.y = given.y;
          panel->desc.width = given.width;
          panel->desc.height = given.height;
          if ((panel->window_flags & GRACEUI_WINDOW_RESIZABLE) == 0) {
            panel->min_width = panel->max_width = given.width; /* its new size is its only one */
            panel->min_height = panel->max_height = given.height;
          }
          if (resized && panel->open) {
            queue_window(panel, panel_id, GRACEUI_WINDOW_RESIZED, 0);
          }
        }
      }
    } else if (panel == NULL || !panel_desc_valid(bounds) || bounds->layer != panel->desc.layer ||
               bounds->flags != panel->desc.flags) {
      status = GRACEUI_REFUSED;
    } else {
      panel->desc.anchor = bounds->anchor;
      panel->desc.x = bounds->x;
      panel->desc.y = bounds->y;
      if (panel->list == NULL) { /* a list's size is GraceUI's (ABI 1.27) */
        panel->desc.width = bounds->width;
        panel->desc.height = bounds->height;
      }
    }
  }
  return record(GRACEUI_MOCK_SET_PANEL_BOUNDS, status, consumer, panel_id, 0, NULL, 0);
}

/* A list's shape against GraceUI's bounds (D76, grace-abi's list_shape_fits): the mock checks no vertex, index or
 * command itself. */
static int list_in_bounds(const GraceUiDrawList* list) {
  if (list == NULL || !fits(list->size, sizeof(GraceUiDrawList))) {
    return 0;
  }
  if ((uint64_t)list->vertex_count * sizeof(GraceUiDrawVert) > GRACEUI_DRAW_VERTEX_BYTES_MAX ||
      (uint64_t)list->index_count * sizeof(uint16_t) > GRACEUI_DRAW_INDEX_BYTES_MAX ||
      list->command_count > GRACEUI_DRAW_COMMANDS_MAX || list->command_size < MOCK_COMMAND_SIZE_10 ||
      list->command_size > GRACEUI_DRAW_COMMAND_SIZE_MAX) {
    return 0;
  }
  return (list->vertex_count == 0 || list->vertices != NULL) && (list->index_count == 0 || list->indices != NULL) &&
         (list->command_count == 0 || list->commands != NULL);
}

static GraceUiStatus mock_submit(GraceUiConsumer consumer, uint64_t panel_id, const GraceUiDrawList* list) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_SUBMIT, consumer, &mod, 0);
  if (status == GRACEUI_OK) {
    if (panel_of(consumer, panel_id) == NULL) {
      status = GRACEUI_REFUSED;
    } else {
      mod->window_closed = 1; /* a submit to its own panel ends the window, taken or not, as GraceUI's does */
      if (panel_of(consumer, panel_id)->list != NULL || !list_in_bounds(list)) { /* a list's panel is GraceUI's to draw */
        status = GRACEUI_REFUSED;
      }
    }
  }
  return record(GRACEUI_MOCK_SUBMIT, status, consumer, panel_id, list != NULL ? list->vertex_count : 0, NULL, 0);
}

/* ABI 1.27 (G54): a place as GraceUI takes it (grace-draw's valid_place). */
static float dot3(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

static int sane3(const float* v) {
  uint32_t i;
  for (i = 0; i < 3; ++i) {
    if (!(v[i] > -1.0e6f && v[i] < 1.0e6f)) { /* not a number is never within */
      return 0;
    }
  }
  return 1;
}

static int about(float value, float wanted) { return value > wanted - 0.02f && value < wanted + 0.02f; }

static int place_valid(const GraceUiPlace* p) {
  return p->flags == 0 && sane3(p->camera) && sane3(p->beside) && sane3(p->faces) && sane3(p->camera_right) &&
         sane3(p->camera_up) && sane3(p->camera_forward) && sane3(p->world_up) &&
         about(dot3(p->camera_right, p->camera_right), 1) && about(dot3(p->camera_up, p->camera_up), 1) &&
         about(dot3(p->camera_forward, p->camera_forward), 1) && about(dot3(p->world_up, p->world_up), 1) &&
         about(dot3(p->camera_right, p->camera_up), 0) && about(dot3(p->camera_right, p->camera_forward), 0) &&
         about(dot3(p->camera_up, p->camera_forward), 0) && p->fov_y > 0.05f && p->fov_y < 3.0f &&
         p->beside_height > 0.05f && p->beside_height < 100 && p->beside_radius >= 0 && p->beside_radius < 100 &&
         (p->aspect == 0 || (p->aspect > 0.2f && p->aspect < 10));
}

/* Its size in the world (ABI 1.30, D539), a word that was reserved before: 0, or within 0.25 to 4. */
static int object_size_valid(const MockMod* mod, const GraceUiPlace* p) {
  return g.minor < 30 || mod->abi_minor < 30 || p->object_size == 0 || (p->object_size >= 0.25f && p->object_size <= 4);
}

/* What stands before it (ABI 1.32, D551): read from a place of its size, by a GraceUI and a mod that know it. */
static uint32_t front_of(const MockMod* mod, const GraceUiPlace* p) {
  return g.minor >= 32 && mod->abi_minor >= 32 && p->size >= sizeof *p ? p->front_count : 0;
}

static int front_valid(const GraceUiPlace* p, uint32_t count, GraceUiCapsule* out) {
  uint32_t i;
  if (count > GRACEUI_FRONT_MAX || (count != 0 && (p->front == NULL || p->front_size < sizeof *out))) {
    return 0;
  }
  for (i = 0; i < count; ++i) {
    memcpy(&out[i], (const unsigned char*)p->front + (size_t)i * p->front_size, sizeof *out);
    if (!sane3(out[i].a) || !sane3(out[i].b) || !(out[i].radius >= 0.01f && out[i].radius <= 2)) {
      return 0;
    }
  }
  return 1;
}

static GraceUiStatus mock_set_panel_place(GraceUiConsumer consumer, uint64_t panel_id, const GraceUiPlace* place) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_SET_PANEL_PLACE, consumer, &mod, 0);
  if (status == GRACEUI_OK) {
    MockPanel* panel = panel_of(consumer, panel_id);
    GraceUiPlace in;
    GraceUiCapsule front[GRACEUI_FRONT_MAX];
    uint32_t count = 0;
    const int whole = place == NULL || fits(place->size, offsetof(GraceUiPlace, front)); /* 1.27's size, or more */
    memset(&in, 0, sizeof in);
    memset(front, 0, sizeof front);
    if (place != NULL && whole) {
      memcpy(&in, place, place->size < sizeof in ? place->size : sizeof in);
      count = front_of(mod, &in);
      place = &in;
    }
    if (panel == NULL || panel->window || !whole || (place != NULL && (!place_valid(place) || !object_size_valid(mod, place) ||
                                                                       !front_valid(place, count, front)))) {
      status = GRACEUI_REFUSED;
    } else if (place == NULL) {
      panel->placed = 0;
      panel->newest_frame = 0;
    } else if (!panel->placed || place->frame == 0 || place->frame >= panel->newest_frame) {
      panel->placed = 1;
      panel->newest_frame = place->frame != 0 ? place->frame : panel->newest_frame;
      panel->place = *place;
      panel->place.size = (uint32_t)sizeof *place;
      memcpy(panel->front, front, sizeof front);
      panel->place.front = count != 0 ? panel->front : NULL;
      panel->place.front_count = count;
      panel->place.front_size = count != 0 ? (uint32_t)sizeof front[0] : 0;
    }
  }
  return record(GRACEUI_MOCK_SET_PANEL_PLACE, status, consumer, panel_id, place != NULL, NULL, 0);
}

static GraceUiStatus mock_set_panel_list(GraceUiConsumer consumer, uint64_t panel_id, const char* json,
                                         uint64_t length) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_SET_PANEL_LIST, consumer, &mod, 0);
  if (status == GRACEUI_OK) {
    MockPanel* panel = panel_of(consumer, panel_id);
    if (panel == NULL || panel->window || mod->abi_minor < 27 ||
        (json != NULL && panel->hook.callback != NULL) || /* one of the two draws a panel */
        (json == NULL ? length != 0
                      : length < 2 || length > GRACEUI_LIST_BYTES_MAX || json[0] != '{' || json[length - 1] != '}')) {
      status = GRACEUI_REFUSED;
    } else {
      free(panel->list);
      panel->list = json != NULL ? copy_text(json, length) : NULL;
      mod->window_closed = 1; /* as a submit ends the registration window */
    }
  }
  return record(GRACEUI_MOCK_SET_PANEL_LIST, status, consumer, panel_id, 0, json,
                within(json, length, GRACEUI_LIST_BYTES_MAX));
}

static GraceUiStatus mock_set_pointer_list(GraceUiConsumer consumer, uint64_t panel_id) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_SET_POINTER_LIST, consumer, &mod, 0);
  if (status == GRACEUI_OK) {
    const MockPanel* panel = panel_id != 0 ? panel_of(consumer, panel_id) : NULL;
    if (panel_id != 0 && (panel == NULL || panel->list == NULL)) {
      status = GRACEUI_REFUSED;
    } else {
      mod->pointer_list = panel_id;
    }
  }
  return record(GRACEUI_MOCK_SET_POINTER_LIST, status, consumer, panel_id, 0, NULL, 0);
}

static GraceUiStatus mock_set_list_pictures(GraceUiConsumer consumer, const GraceUiPictureSheet* sheet) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_SET_LIST_PICTURES, consumer, &mod, 0);
  if (status == GRACEUI_OK && sheet != NULL &&
      (!fits(sheet->size, sizeof *sheet) || sheet->width > GRACEUI_SHEET_SIDE_MAX ||
       sheet->height > GRACEUI_SHEET_SIDE_MAX || sheet->cell_width < 16 || sheet->cell_width > 512 ||
       sheet->cell_width > sheet->width || sheet->cell_height < 16 || sheet->cell_height > 512 ||
       sheet->cell_height > sheet->height || sheet->row_bytes / 4 < sheet->width || sheet->pixels == NULL)) {
    status = GRACEUI_REFUSED;
  }
  /* Its value: how many pictures the sheet has room for, 0 for none. */
  return record(GRACEUI_MOCK_SET_LIST_PICTURES, status, consumer, 0,
                status == GRACEUI_OK && sheet != NULL
                    ? (sheet->width / sheet->cell_width) * (sheet->height / sheet->cell_height)
                    : 0,
                NULL, 0);
}

/* The keys tap_list refuses: GraceUI goes by their places (grace-input's tap_key), the mock by their virtual keys. */
static int tap_key(uint32_t vk) {
  return vk > 0x07 && vk <= 0xFE && vk != 0x1B && !(vk >= 0x10 && vk <= 0x12) && !(vk >= 0x5B && vk <= 0x5D) &&
         vk != 0x5F && vk != 0x2C && !(vk >= 0x70 && vk <= 0x87) && !(vk >= 0xA0 && vk <= 0xA5);
}

/* Whether nothing of the player's can reach the game: the mod holds all three devices, or they are held back for it. */
static int tap_covered(GraceUiConsumer consumer) {
  const uint32_t all = GRACEUI_WANT_KEYBOARD | GRACEUI_WANT_MOUSE | GRACEUI_WANT_PAD;
  return g.held_back == consumer || (g.holder == consumer && (g.holder_wants & all) == all);
}

/* The taps that do something at once: the choice, the talk (ABI 1.30, D542), and off a page of goods (1.33, D556). */
static int tap_decides(uint32_t action) {
  return action == GRACEUI_TAP_CHOOSE || action == GRACEUI_TAP_TALK || action == GRACEUI_TAP_BACK;
}

/* ABI 1.33 (D556): whether the player's press of the button of a list of the mod's goes for taps on a page of goods now.
 * The mock has no clock: it goes until graceui_mock_end_press, two choices, a tap that ends early, or danger. */
static int press_goes(GraceUiConsumer consumer) { return g.press_owner != 0 && g.press_owner == consumer; }

static uint32_t goods_refusal(const MockMod* mod) {
  if (!mod->names_goods || !mod->goods_allowed) return GRACEUI_TAP_NOT_ALLOWED;
  if (world_flags() & (GRACEUI_WORLD_DANGER | GRACEUI_WORLD_LOADING)) return GRACEUI_TAP_NOT_NOW;
  if (!press_goes(mod->handle)) return GRACEUI_TAP_NO_PRESS;
  if (g.holder != 0 && g.holder != mod->handle) return GRACEUI_TAP_INPUT_HELD;
  return GRACEUI_TAP_TAKEN;
}

static uint32_t tap_refusal(const MockMod* mod) {
  if (!mod->taps_allowed) return GRACEUI_TAP_NOT_ALLOWED;
  if (world_flags() & (GRACEUI_WORLD_DANGER | GRACEUI_WORLD_LOADING)) return GRACEUI_TAP_NOT_NOW;
  if (g.holder != 0 && g.holder != mod->handle) return GRACEUI_TAP_INPUT_HELD;
  return GRACEUI_TAP_TAKEN;
}

/* Whether `tap` names an action that goes where it is for. */
static int tap_known(const MockMod* mod, const GraceUiListTap* tap) {
  if (tap->where == GRACEUI_TAP_ON_GOODS && g.minor >= 33 && mod->abi_minor >= 33) {
    return tap->action >= GRACEUI_TAP_UP && tap->action <= GRACEUI_TAP_NEXT_KIND && tap->action != GRACEUI_TAP_TALK;
  }
  return tap->where == GRACEUI_TAP_ON_LIST && tap->action >= GRACEUI_TAP_UP &&
         tap->action <= (g.minor >= 30 ? GRACEUI_TAP_TALK : GRACEUI_TAP_CHOOSE);
}

static GraceUiStatus mock_tap_list(GraceUiConsumer consumer, const GraceUiListTap* tap, GraceUiTapAnswer* answer) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_TAP_LIST, consumer, &mod, 0);
  if (status == GRACEUI_OK &&
      (tap == NULL || !fits(tap->size, sizeof *tap) || answer == NULL || !fits(answer->size, sizeof *answer) ||
       mod->abi_minor < 29 || !tap_known(mod, tap) || !tap_key(tap->key))) {
    status = GRACEUI_REFUSED;
  }
  if (status == GRACEUI_OK) {
    const int goods = tap->where == GRACEUI_TAP_ON_GOODS;
    const int spends = goods && tap->action == GRACEUI_TAP_CHOOSE;
    answer->answer = goods                                                  ? goods_refusal(mod)
                     : tap->action == GRACEUI_TAP_TALK && !mod->names_talk  ? GRACEUI_TAP_NOT_ALLOWED
                                                                            : tap_refusal(mod);
    answer->ticket = 0;
    if (answer->answer == GRACEUI_TAP_TAKEN && spends && g.press_choices == 0) {
      answer->answer = GRACEUI_TAP_NO_PRESS; /* both have been made */
    }
    if (answer->answer == GRACEUI_TAP_TAKEN && g.looking && g.held_back != consumer) {
      answer->answer = GRACEUI_TAP_PLAYER; /* the mouse's movement reaches the game (ABI 1.30, D540) */
    }
    if (answer->answer == GRACEUI_TAP_TAKEN && g.held_back != 0 && g.held_back != consumer) {
      answer->answer = GRACEUI_TAP_UNDER_WAY; /* that mod is looking at the line it will choose */
    }
    if (answer->answer == GRACEUI_TAP_TAKEN && tap_decides(tap->action) && !tap_covered(consumer)) {
      answer->answer = GRACEUI_TAP_NOT_HELD_BACK;
    }
    if (answer->answer == GRACEUI_TAP_TAKEN && g.player_key && !tap_covered(consumer)) {
      answer->answer = GRACEUI_TAP_PLAYER;
    }
    if (answer->answer == GRACEUI_TAP_TAKEN && g.tap_ticket != 0) {
      answer->answer = GRACEUI_TAP_UNDER_WAY;
    }
    if (answer->answer == GRACEUI_TAP_TAKEN) {
      g.tap_ticket = ++g.taps_taken;
      g.tap_owner = consumer;
      g.tap_action = tap->action;
      g.tap_pressed = tap->key;
      g.press_choices -= spends ? 1u : 0u;
      answer->ticket = g.tap_ticket;
    }
  }
  return record(GRACEUI_MOCK_TAP_LIST, status, consumer, tap != NULL && status == GRACEUI_OK ? tap->key : 0,
                tap != NULL && status == GRACEUI_OK ? tap->action : 0, NULL, 0);
}

static GraceUiStatus mock_hold_back_player(GraceUiConsumer consumer, GraceUiTapAnswer* answer) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_HOLD_BACK_PLAYER, consumer, &mod, 0);
  if (status == GRACEUI_OK && (answer == NULL || !fits(answer->size, sizeof *answer) || mod->abi_minor < 29)) {
    status = GRACEUI_REFUSED;
  }
  if (status == GRACEUI_OK) {
    /* allowed goods and no lists: held back for a choice there, by the goods' rules (D556) */
    answer->answer = !mod->taps_allowed && mod->names_goods && mod->goods_allowed ? goods_refusal(mod) : tap_refusal(mod);
    answer->ticket = 0;
    if (answer->answer == GRACEUI_TAP_TAKEN && ((g.held_back != 0 && g.held_back != consumer) ||
                                                (g.tap_ticket != 0 && g.tap_owner != consumer))) {
      answer->answer = GRACEUI_TAP_UNDER_WAY;
    }
    if (answer->answer == GRACEUI_TAP_TAKEN) {
      g.held_back = consumer;
    }
  }
  return record(GRACEUI_MOCK_HOLD_BACK_PLAYER, status, consumer, 0, 0, NULL, 0);
}

static GraceUiStatus show(uint32_t slot, GraceUiConsumer consumer, uint64_t panel_id, uint32_t shown) {
  MockMod* mod;
  GraceUiStatus status = gate(slot, consumer, &mod, 0);
  if (status == GRACEUI_OK) {
    MockPanel* panel = panel_of(consumer, panel_id);
    if (panel == NULL || (panel->window && shown)) {
      status = GRACEUI_REFUSED; /* a window opens with open_window (G46) */
    } else if (panel->window) {
      close_window(panel_id, GRACEUI_WINDOW_BY_MOD, 1); /* hide_panel closes it, its mod told why */
    } else {
      panel->shown = shown;
      if (!shown && g.holder == consumer && g.holder_panel == panel_id) {
        end_holder(GRACEUI_CLOSED_RELEASED); /* the holding panel hidden */
      }
    }
  }
  return record(slot, status, consumer, panel_id, shown, NULL, 0);
}

static GraceUiStatus mock_show_panel(GraceUiConsumer consumer, uint64_t panel_id) {
  return show(GRACEUI_MOCK_SHOW_PANEL, consumer, panel_id, 1);
}

static GraceUiStatus mock_hide_panel(GraceUiConsumer consumer, uint64_t panel_id) {
  return show(GRACEUI_MOCK_HIDE_PANEL, consumer, panel_id, 0);
}

static GraceUiStatus mock_request_input(GraceUiConsumer consumer, const GraceUiInputRequest* request,
                                        GraceUiInputAnswer* answer) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_REQUEST_INPUT, consumer, &mod, 0);
  uint32_t flags = 0;
  if (status == GRACEUI_OK) {
    const MockPanel* panel = request != NULL ? panel_of(consumer, request->panel) : NULL;
    int modal = request != NULL && request->kind == GRACEUI_HOLDER_MODAL;
    /* ABI 1.1's flags, and 1.19's pointer start: a request smaller than 1.19's may not name it. */
    const int sized_19 = request != NULL && fits(request->size, offsetof(GraceUiInputRequest, pointer_y) + 4);
    const uint32_t known = GRACEUI_INPUT_EVENTS | (sized_19 ? GRACEUI_INPUT_POINTER_AT : 0u) |
                           (g.minor >= 30 && mod->abi_minor >= 30 ? GRACEUI_INPUT_LOOK : 0u); /* ABI 1.30's */
    flags = request != NULL && fits(request->size, offsetof(GraceUiInputRequest, reserved2) + 4) ? request->flags : 0;
    if (request == NULL || answer == NULL || !fits(request->size, offsetof(GraceUiInputRequest, flags)) ||
        !fits(answer->size, sizeof(GraceUiInputAnswer)) ||
        (request->kind != GRACEUI_HOLDER_PANEL && !modal) || request->wants == 0 || (request->wants & ~7u) != 0 ||
        (flags & ~known) != 0 || panel == NULL ||
        ((flags & GRACEUI_INPUT_LOOK) != 0 && (request->wants & GRACEUI_WANT_MOUSE) == 0) ||
        ((flags & GRACEUI_INPUT_POINTER_AT) != 0 &&
         ((request->wants & GRACEUI_WANT_MOUSE) == 0 || !(request->pointer_x >= 0.0f) ||
          !(request->pointer_y >= 0.0f) || request->pointer_x > panel->desc.width ||
          request->pointer_y > panel->desc.height)) ||
        (panel->desc.flags & GRACEUI_PANEL_TAKES_INPUT) == 0 || modal != (panel->desc.layer == GRACEUI_LAYER_MODAL) ||
        panel->window) {
      status = GRACEUI_REFUSED; /* a window takes input with open_window (G46) */
    } else {
      GraceUiInputAnswer out;
      uint32_t world = world_flags();
      memset(&out, 0, sizeof out);
      out.size = answer->size;
      if (!panel->shown) {
        out.answer = GRACEUI_INPUT_NOT_NOW;
        out.why = GRACEUI_NOT_NOW_NOT_READY; /* a hidden view cannot be shown holding input */
      } else if (g.holder == consumer) {
        out.answer = GRACEUI_INPUT_GRANTED; /* asked again: it still holds it, for the panel it names now */
        if (g.holder_panel != request->panel && g.minor >= 31 && mod->abi_minor >= 31) {
          g.holder_wants = request->wants; /* another panel, with what this request names (D550) */
          g.pointer_shape = GRACEUI_POINTER_ARROW;
        }
        g.holder_panel = request->panel;
        g.holder_events = g.holder_events || (flags & GRACEUI_INPUT_EVENTS) != 0;
        g.may_look = (flags & GRACEUI_INPUT_LOOK) != 0;
        graceui_mock_look(g.may_look && g.looking);
      } else if (g.holder != 0) {
        const MockMod* holder = mod_of(g.holder);
        out.answer = GRACEUI_INPUT_REFUSED;
        out.holder_kind = GRACEUI_HOLDER_PANEL;
        if (holder != NULL) {
          memcpy(out.holder, holder->id, strlen(holder->id) + 1);
        }
      } else if (g.desktop || g.menu_open) {
        out.answer = GRACEUI_INPUT_REFUSED; /* GraceUI's menu (or its desktop, G46) has it */
        out.holder_kind = GRACEUI_HOLDER_MENU;
        memcpy(out.holder, "graceui", 8);
      } else if (g.input_answer == GRACEUI_INPUT_REFUSED) {
        out.answer = GRACEUI_INPUT_REFUSED;
        out.holder_kind = strcmp(g.input_holder_name, "graceui") == 0 ? GRACEUI_HOLDER_MENU : GRACEUI_HOLDER_PANEL;
        memcpy(out.holder, g.input_holder_name, sizeof out.holder);
      } else if (g.input_answer == GRACEUI_INPUT_NOT_NOW ||
                 (world & (GRACEUI_WORLD_DANGER | GRACEUI_WORLD_LOADING | GRACEUI_WORLD_GAME_MENU)) != 0) {
        out.answer = GRACEUI_INPUT_NOT_NOW;
        if (g.input_answer == GRACEUI_INPUT_NOT_NOW) {
          out.why = g.input_why;
        } else if ((world & GRACEUI_WORLD_DANGER) != 0) {
          out.why = GRACEUI_NOT_NOW_DANGER;
        } else if ((world & GRACEUI_WORLD_LOADING) != 0) {
          out.why = GRACEUI_NOT_NOW_LOADING;
        } else {
          out.why = GRACEUI_NOT_NOW_GAME_MENU;
        }
      } else {
        out.answer = GRACEUI_INPUT_GRANTED;
        g.holder = consumer;
        g.holder_panel = request->panel;
        g.holder_events = (flags & GRACEUI_INPUT_EVENTS) != 0;
        g.may_look = (flags & GRACEUI_INPUT_LOOK) != 0;
        g.looking = 0;
        g.holder_wants = request->wants;
        g.holder_modal = (uint32_t)modal;
        g.pointer_shape = GRACEUI_POINTER_ARROW;
        g.pointer_at = (flags & GRACEUI_INPUT_POINTER_AT) != 0;
        g.pointer_x = g.pointer_at ? request->pointer_x : 0.0f;
        g.pointer_y = g.pointer_at ? request->pointer_y : 0.0f;
      }
      memcpy(answer, &out, sizeof out);
    }
  }
  return record(GRACEUI_MOCK_REQUEST_INPUT, status, consumer, request != NULL ? request->panel : 0, flags, NULL, 0);
}

static GraceUiStatus mock_release_input(GraceUiConsumer consumer) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_RELEASE_INPUT, consumer, &mod, 0);
  if (status == GRACEUI_OK && g.holder == consumer) {
    end_holder(GRACEUI_CLOSED_RELEASED);
  }
  return record(GRACEUI_MOCK_RELEASE_INPUT, status, consumer, 0, 0, NULL, 0);
}

/* A key no hotkey takes as its own (graceui.h: not Escape, a modifier or a mouse button). */
static int reserved_key(uint32_t key) {
  switch (key) {
    case 0x01: case 0x02: case 0x04: case 0x05: case 0x06: /* the mouse's buttons */
    case 0x10: case 0x11: case 0x12:                       /* Shift, Ctrl, Alt */
    case 0x1B:                                             /* Escape */
    case 0x5B: case 0x5C:                                  /* the Windows keys */
    case 0xA0: case 0xA1: case 0xA2: case 0xA3: case 0xA4: case 0xA5:
      return 1;
    default:
      return key > 0xFE;
  }
}

static int one_button(uint32_t bits) {
  return bits != 0 && (bits & (bits - 1)) == 0 && (bits & ~(uint32_t)MOCK_CHORD_BUTTONS) == 0;
}

static int valid_chord(uint32_t chord) {
  return one_button(chord & 0xFFFFu) && one_button(chord >> 16) && (chord & 0xFFFFu) != chord >> 16;
}

static GraceUiStatus mock_register_hotkey(GraceUiConsumer consumer, const GraceUiHotkeyDesc* hotkey,
                                          uint32_t* hotkey_id) {
  MockMod* mod;
  uint32_t id = 0;
  GraceUiStatus status = gate(GRACEUI_MOCK_REGISTER_HOTKEY, consumer, &mod, 0);
  if (status == GRACEUI_OK) {
    const uint32_t modifiers = hotkey != NULL ? hotkey->modifiers : 0;
    const uint32_t chord = hotkey != NULL && g.minor >= 3 ? hotkey->pad_chord : 0; /* before 1.3: not read */
    const int named = hotkey != NULL && hotkey_id != NULL && fits(hotkey->size, offsetof(GraceUiHotkeyDesc, opens)) &&
                      valid_name(hotkey->action, hotkey->action_length, 1, 32);
    /* A page key (ABI 1.13, D306): read from a desc of 1.13's size, at a minor that has it; a page id, no chord. */
    const int page_key = named && g.minor >= 13 && fits(hotkey->size, sizeof(GraceUiHotkeyDesc)) &&
                         (hotkey->opens != NULL || hotkey->opens_length != 0);
    const int page_ok = !page_key || (chord == 0 && valid_page_id(hotkey->opens, hotkey->opens_length));
    int same_action = 0;
    uint32_t i;
    for (i = 0; named && i < g.hotkey_count; ++i) {
      if (g.hotkeys[i].owner == consumer && strlen(g.hotkeys[i].action) == hotkey->action_length &&
          memcmp(g.hotkeys[i].action, hotkey->action, (size_t)hotkey->action_length) == 0) {
        same_action = 1;
      }
    }
    if (!named || same_action || hotkey->name == NULL || hotkey->name_length == 0 || hotkey->name_length > 64 ||
        (modifiers & ~7u) != 0 || reserved_key(hotkey->key) ||
        (hotkey->key == 0x73 && (modifiers & GRACEUI_MOD_ALT) != 0) || (chord != 0 && !valid_chord(chord)) ||
        !page_ok) {
      status = GRACEUI_REFUSED;
    } else if (chord != 0 && mod->abi_minor < 3) {
      status = GRACEUI_NOT_YET;
    } else {
      uint32_t live = 0;
      for (i = 0; i < g.hotkey_count; ++i) {
        live += g.hotkeys[i].owner != 0;
      }
      if (mod->hotkeys == GRACEUI_HOTKEYS_PER_MOD || live == MOCK_HOTKEYS_MAX || g.hotkey_count == MOCK_HOTKEY_IDS) {
        status = GRACEUI_FULL;
      } else {
        MockHotkey* made = &g.hotkeys[g.hotkey_count++];
        int key_taken = hotkey->key == 0 || hotkey->key == MOCK_MENU_KEY; /* the menu key, whatever the modifiers */
        int chord_taken = chord == 0;
        for (i = 0; i + 1 < g.hotkey_count; ++i) { /* a default another hotkey has already is not bound (D164) */
          const MockHotkey* other = &g.hotkeys[i];
          if (other->owner == 0) {
            continue;
          }
          if (hotkey->key != 0 && (other->bound & GRACEUI_HOTKEY_KEY_BOUND) != 0 && other->key == hotkey->key &&
              other->modifiers == modifiers) {
            key_taken = 1;
          }
          if (chord != 0 && (other->bound & GRACEUI_HOTKEY_CHORD_BOUND) != 0 && other->pad_chord == chord) {
            chord_taken = 1;
          }
        }
        memset(made, 0, sizeof *made);
        made->owner = consumer;
        memcpy(made->action, hotkey->action, (size_t)hotkey->action_length);
        made->key = hotkey->key;
        made->modifiers = modifiers;
        made->pad_chord = chord;
        made->enabled = 1;
        if (page_key) {
          memcpy(made->opens, hotkey->opens, (size_t)hotkey->opens_length);
        }
        made->bound = (key_taken ? 0u : GRACEUI_HOTKEY_KEY_BOUND) | (chord_taken ? 0u : GRACEUI_HOTKEY_CHORD_BOUND);
        ++mod->hotkeys;
        id = g.hotkey_count;
        *hotkey_id = id;
        /* unbound when it names no default, or when a default it names is taken (D164, D204) */
        status = (hotkey->key == 0 && chord == 0) || (hotkey->key != 0 && key_taken) || (chord != 0 && chord_taken)
                     ? GRACEUI_UNBOUND
                     : GRACEUI_OK;
      }
    }
  }
  return record(GRACEUI_MOCK_REGISTER_HOTKEY, status, consumer, id, hotkey != NULL ? hotkey->key : 0,
                hotkey != NULL ? hotkey->action : NULL,
                hotkey != NULL ? within(hotkey->action, hotkey->action_length, 32) : 0);
}

static MockHotkey* hotkey_of(GraceUiConsumer consumer, uint32_t hotkey_id) {
  return hotkey_id >= 1 && hotkey_id <= g.hotkey_count && consumer != 0 && g.hotkeys[hotkey_id - 1].owner == consumer
             ? &g.hotkeys[hotkey_id - 1]
             : NULL;
}

static GraceUiStatus mock_notice(GraceUiConsumer consumer, const GraceUiNotice* notice) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_NOTICE, consumer, &mod, 1);
  if (status == GRACEUI_OK && g.inactive != 0 && g.inactive != GRACEUI_INACTIVE_ANTI_CHEAT) {
    status = GRACEUI_INACTIVE; /* nothing is drawn this session; in the notice-only mode notices still show (D88) */
  }
  if (status == GRACEUI_OK) {
    if (notice == NULL || !fits(notice->size, sizeof(GraceUiNotice)) || notice->text_length > GRACEUI_NOTICE_TEXT_MAX ||
        (notice->text_length == 0 && notice->key == 0) || (notice->text_length != 0 && notice->text == NULL) ||
        notice->tone > 2u) {
      status = GRACEUI_REFUSED;
    }
  }
  return record(GRACEUI_MOCK_NOTICE, status, consumer, notice != NULL ? notice->key : 0,
                notice != NULL ? notice->tone : 0, notice != NULL ? notice->text : NULL,
                notice != NULL ? within(notice->text, notice->text_length, GRACEUI_NOTICE_TEXT_MAX) : 0);
}

static GraceUiStatus mock_set_world_state(GraceUiConsumer consumer, const GraceUiWorldState* state) {
  MockMod* mod;
  const uint32_t known = GRACEUI_WORLD_DANGER | GRACEUI_WORLD_LOADING | GRACEUI_WORLD_GAME_MENU | GRACEUI_WORLD_TITLE |
                         GRACEUI_WORLD_MULTIPLAYER | GRACEUI_WORLD_ANTI_CHEAT;
  GraceUiStatus status = gate(GRACEUI_MOCK_SET_WORLD_STATE, consumer, &mod, 0);
  if (status == GRACEUI_OK && (state == NULL || !fits(state->size, sizeof(GraceUiWorldState)) ||
                               (state->flags & ~known) != 0)) {
    status = GRACEUI_REFUSED;
  }
  if (status == GRACEUI_OK) {
    uint32_t now;
    mod->world = state->flags;
    now = world_flags();
    if ((now & (GRACEUI_WORLD_DANGER | GRACEUI_WORLD_LOADING)) != 0) {
      g.press_owner = 0; /* nothing more goes by a press before it (D556) */
    }
    if ((now & GRACEUI_WORLD_DANGER) != 0) {
      end_holder(GRACEUI_CLOSED_DANGER); /* danger closes every view at once (invariant 9) */
      close_desktop(GRACEUI_WINDOW_BY_DANGER);
    } else if ((now & GRACEUI_WORLD_LOADING) != 0) {
      end_holder(GRACEUI_CLOSED_LOADING);
      close_desktop(GRACEUI_WINDOW_BY_DESKTOP);
    }
  }
  return record(GRACEUI_MOCK_SET_WORLD_STATE, status, consumer, state != NULL ? state->flags : 0, 0, NULL, 0);
}

static GraceUiStatus mock_log(GraceUiConsumer consumer, uint32_t level, const char* text, uint64_t text_length) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_LOG, consumer, &mod, 0);
  if (status == GRACEUI_OK) {
    if (g.minor < 14) {
      status = GRACEUI_NOT_YET; /* before ABI 1.14 GraceUI declares log without providing it: the line is kept all the
                                   same */
    } else if (level > GRACEUI_LOG_ERROR || text == NULL || text_length == 0 || text_length > MOCK_LOG_TEXT_MAX) {
      status = GRACEUI_REFUSED; /* GraceUI refuses as well a text that is not UTF-8; the mock keeps every line, where
                                   GraceUI drops past its budget of 32 at once and 8 a second (D323) */
    }
  }
  return record(GRACEUI_MOCK_LOG, status, consumer, level, 0, text, within(text, text_length, MOCK_LOG_TEXT_MAX));
}

static GraceUiStatus mock_set_caret(GraceUiConsumer consumer, const GraceUiCaret* caret) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_SET_CARET, consumer, &mod, 0);
  if (status == GRACEUI_OK &&
      (caret == NULL || !fits(caret->size, sizeof(GraceUiCaret)) || panel_of(consumer, caret->panel) == NULL)) {
    status = GRACEUI_REFUSED;
  }
  return record(GRACEUI_MOCK_SET_CARET, status, consumer, caret != NULL ? caret->panel : 0, 0, NULL, 0);
}

static GraceUiStatus mock_describe_hotkey(GraceUiConsumer consumer, uint32_t hotkey_id, GraceUiHotkeyBinding* binding) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_DESCRIBE_HOTKEY, consumer, &mod, 0);
  if (status == GRACEUI_OK) {
    const MockHotkey* hotkey = hotkey_of(consumer, hotkey_id);
    if (hotkey == NULL || binding == NULL || !fits(binding->size, sizeof(GraceUiHotkeyBinding))) {
      status = GRACEUI_REFUSED;
    } else {
      GraceUiHotkeyBinding out; /* the defaults it registered: the mock has no Hotkeys page to rebind them, and no
                                   key names */
      memset(&out, 0, sizeof out);
      out.size = binding->size;
      out.bound = hotkey->bound;
      out.key = (hotkey->bound & GRACEUI_HOTKEY_KEY_BOUND) != 0 ? hotkey->key : 0;
      out.modifiers = (hotkey->bound & GRACEUI_HOTKEY_KEY_BOUND) != 0 ? hotkey->modifiers : 0;
      out.pad_chord = (hotkey->bound & GRACEUI_HOTKEY_CHORD_BOUND) != 0 ? hotkey->pad_chord : 0;
      memcpy(binding, &out, sizeof out);
    }
  }
  return record(GRACEUI_MOCK_DESCRIBE_HOTKEY, status, consumer, hotkey_id, 0, NULL, 0);
}

static GraceUiStatus mock_wake_event(GraceUiConsumer consumer, void** event) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_WAKE_EVENT, consumer, &mod, 0);
  if (status == GRACEUI_OK) {
    status = event == NULL ? GRACEUI_REFUSED : GRACEUI_NOT_YET; /* no event to wait on, and no "wake" cap: a test polls */
  }
  if (event != NULL) {
    *event = NULL;
  }
  return record(GRACEUI_MOCK_WAKE_EVENT, status, consumer, 0, 0, NULL, 0);
}

static GraceUiStatus mock_set_on_present(GraceUiConsumer consumer, uint64_t panel_id, const GraceUiPresentHook* hook) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_SET_ON_PRESENT, consumer, &mod, 0);
  if (status == GRACEUI_OK) {
    MockPanel* panel = panel_of(consumer, panel_id);
    if (panel == NULL || hook == NULL || !fits(hook->size, sizeof(GraceUiPresentHook)) ||
        (hook->callback != NULL && panel->list != NULL)) {
      status = GRACEUI_REFUSED;
    } else if (hook->callback != NULL &&
               (hook->vertex_capacity == 0 ||
                (uint64_t)hook->vertex_capacity * sizeof(GraceUiDrawVert) > GRACEUI_DRAW_VERTEX_BYTES_MAX ||
                hook->index_capacity == 0 ||
                (uint64_t)hook->index_capacity * sizeof(uint16_t) > GRACEUI_DRAW_INDEX_BYTES_MAX ||
                hook->command_capacity == 0 || hook->command_capacity > GRACEUI_DRAW_COMMANDS_MAX)) {
      status = GRACEUI_REFUSED;
    } else if (hook->callback != NULL && panel->hook.callback == NULL &&
               (mod->present_hooks == GRACEUI_PRESENT_HOOKS_PER_MOD || g.present_hooks == GRACEUI_PRESENT_HOOKS_MAX)) {
      status = GRACEUI_FULL;
    } else {
      if (hook->callback != NULL && panel->hook.callback == NULL) {
        ++mod->present_hooks;
        ++g.present_hooks;
      } else if (hook->callback == NULL && panel->hook.callback != NULL) {
        --mod->present_hooks;
        --g.present_hooks;
      }
      panel->hook = *hook;
      if (hook->callback != NULL) {
        mod->window_closed = 1;
      }
    }
  }
  return record(GRACEUI_MOCK_SET_ON_PRESENT, status, consumer, panel_id,
                hook != NULL && hook->callback != NULL ? 1u : 0u, NULL, 0);
}

static GraceUiStatus mock_pad_keyboard(GraceUiConsumer consumer, const GraceUiPadKeyboard* keyboard) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_PAD_KEYBOARD, consumer, &mod, 0);
  if (status == GRACEUI_OK && keyboard != NULL) { /* a null keyboard closes the one open, or none: ok */
    if (!fits(keyboard->size, sizeof(GraceUiPadKeyboard)) || panel_of(consumer, keyboard->panel) == NULL ||
        keyboard->mode > GRACEUI_PAD_KEYBOARD_NUMERIC || !(keyboard->width > 0.0f) || !(keyboard->height > 0.0f) ||
        !(keyboard->x == keyboard->x) || !(keyboard->y == keyboard->y) || g.holder != consumer) {
      status = GRACEUI_REFUSED; /* the holder's field alone */
    }
  }
  return record(GRACEUI_MOCK_PAD_KEYBOARD, status, consumer, keyboard != NULL ? keyboard->panel : 0,
                keyboard != NULL ? keyboard->mode : 0, NULL, 0);
}

/* answer_file (ABI 1.24, D464): the file checked as GraceUI checks it (grace-serve's file_name_ok). */
static int file_name_taken(const char* name, uint64_t length) {
  static const char* const kKinds[] = {".7z", ".zip", ".txt", ".json", ".toml"};
  uint64_t i;
  size_t k;
  if (name == NULL || length == 0 || length > GRACEUI_FILE_NAME_MAX) {
    return 0;
  }
  for (i = 0; i < length; ++i) {
    const char c = name[i];
    const int word = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    if (!word && (i == 0 || (c != ' ' && c != '.' && c != '_' && c != '-'))) {
      return 0;
    }
  }
  for (k = 0; k < sizeof kKinds / sizeof kKinds[0]; ++k) {
    const size_t end = strlen(kKinds[k]);
    if (length > end && memcmp(name + length - end, kKinds[k], end) == 0) {
      return 1;
    }
  }
  return 0;
}

static GraceUiStatus mock_answer_file(GraceUiConsumer consumer, uint64_t reply, const char* frame,
                                      uint64_t frame_length, const GraceUiFile* file) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_ANSWER_FILE, consumer, &mod, 0);
  if (status == GRACEUI_OK) {
    MockReply* known = reply >= 2 && reply - 2 < g.reply_count ? &g.replies[reply - 2] : NULL;
    if (known == NULL || known->owner != consumer || known->answered || known->tile || frame == NULL ||
        frame_length == 0 || frame_length > GRACEUI_FRAME_TO_PAGE_MAX || file == NULL ||
        !fits(file->size, sizeof(GraceUiFile)) || file->bytes == NULL || file->length == 0 ||
        file->length > GRACEUI_FILE_MAX || !file_name_taken(file->name, file->name_length)) {
      status = GRACEUI_REFUSED; /* and the command still waits */
    } else {
      known->answered = 1;
      known->frame = copy_text(frame, frame_length);
      known->file_name = copy_text(file->name, file->name_length);
      known->file_bytes = malloc((size_t)file->length);
      if (known->file_bytes == NULL) {
        abort();
      }
      memcpy(known->file_bytes, file->bytes, (size_t)file->length);
      known->file_length = file->length;
    }
  }
  return record(GRACEUI_MOCK_ANSWER_FILE, status, consumer, reply, 0, frame,
                within(frame, frame_length, GRACEUI_FRAME_TO_PAGE_MAX));
}

/* answer_tile (ABI 1.12, D298): checked as abi_table.cpp's and the registry's are. */
static GraceUiStatus mock_answer_tile(GraceUiConsumer consumer, uint64_t reply, const GraceUiTile* tile) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_ANSWER_TILE, consumer, &mod, 0);
  uint32_t tile_status = 0;
  if (status == GRACEUI_OK) {
    MockReply* known = reply >= 2 && reply - 2 < g.reply_count ? &g.replies[reply - 2] : NULL;
    GraceUiTile in;
    memset(&in, 0, sizeof in);
    if (tile != NULL && fits(tile->size, sizeof in)) {
      memcpy(&in, tile, sizeof in);
      tile_status = in.status;
    }
    if (tile == NULL || !fits(tile->size, sizeof in) || known == NULL || known->owner != consumer || !known->tile ||
        known->answered) {
      status = GRACEUI_REFUSED;
    } else if (known->timed_out) {
      known->answered = 1; /* told once; after that it waits for nothing */
      status = GRACEUI_TOO_LATE;
    } else if (in.status == GRACEUI_TILE_BYTES
                   ? in.bytes == NULL || in.length != known->tile_length
                   : (in.status != GRACEUI_TILE_NONE && in.status != GRACEUI_TILE_STALE) || in.bytes != NULL ||
                         in.length != 0) {
      status = GRACEUI_REFUSED; /* and the request still waits for a right answer */
    } else {
      known->answered = 1;
      known->tile_status = in.status;
      if (in.status == GRACEUI_TILE_BYTES) {
        known->tile_bytes = malloc((size_t)in.length);
        if (known->tile_bytes == NULL) {
          abort(); /* a test's mock out of memory: nothing sensible to answer */
        }
        memcpy(known->tile_bytes, in.bytes, (size_t)in.length);
        known->tile_bytes_length = in.length;
      }
    }
  }
  return record(GRACEUI_MOCK_ANSWER_TILE, status, consumer, reply, tile_status, NULL, 0);
}

static GraceUiStatus mock_set_hotkey_enabled(GraceUiConsumer consumer, uint32_t hotkey_id, uint32_t enabled) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_SET_HOTKEY_ENABLED, consumer, &mod, 0);
  if (status == GRACEUI_OK) {
    MockHotkey* hotkey = hotkey_of(consumer, hotkey_id);
    if (hotkey == NULL) {
      status = GRACEUI_REFUSED;
    } else {
      hotkey->enabled = enabled != 0;
    }
  }
  return record(GRACEUI_MOCK_SET_HOTKEY_ENABLED, status, consumer, hotkey_id, enabled != 0, NULL, 0);
}

/* ---- The table, cut to a minor's size; the caps a minor's GraceUI names. */

/* create_window and open_window (ABI 1.16, G46): a window is a panel GraceUI places in its desktop, made closed. */

static int window_size_valid(float value, int none) {
  return (none && value == 0.0f) || (value >= 1.0f && value <= 16384.0f);
}

static int valid_window_key(const char* key, uint64_t length) {
  uint64_t i;
  if (key == NULL || length == 0 || length > GRACEUI_MOCK_WINDOW_KEY_MAX) {
    return 0;
  }
  for (i = 0; i < length; ++i) {
    const char c = key[i];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) {
      return 0;
    }
  }
  return 1;
}

/* A window's title: no control character (GraceUI itself also refuses bytes that are not UTF-8). */
static int title_plain(const char* title, uint64_t length) {
  uint64_t i;
  for (i = 0; i < length; ++i) {
    if ((unsigned char)title[i] < 0x20 || title[i] == 0x7F) {
      return 0;
    }
  }
  return 1;
}

static GraceUiStatus mock_create_window(GraceUiConsumer consumer, const GraceUiWindowDesc* window,
                                        uint64_t* panel_id) {
  MockMod* mod;
  uint64_t id = 0;
  GraceUiStatus status = gate(GRACEUI_MOCK_CREATE_WINDOW, consumer, &mod, 0);
  if (status == GRACEUI_OK) {
    const uint32_t flags = GRACEUI_WINDOW_RESIZABLE | GRACEUI_WINDOW_TAKES_ESCAPE;
    uint32_t i;
    int taken = 0;
    if (panel_id == NULL || window == NULL || !fits(window->size, sizeof(GraceUiWindowDesc)) ||
        (window->flags & ~flags) != 0 || window->reserved != 0 || window->title_length > 64 ||
        (window->title_length != 0 && window->title == NULL) || !title_plain(window->title, window->title_length) ||
        !valid_window_key(window->key, window->key_length) ||
        !window_size_valid(window->width, 0) || !window_size_valid(window->height, 0) ||
        !window_size_valid(window->min_width, 1) || !window_size_valid(window->min_height, 1) ||
        !window_size_valid(window->max_width, 1) || !window_size_valid(window->max_height, 1) ||
        (window->max_width != 0.0f && window->min_width > window->max_width) ||
        (window->max_height != 0.0f && window->min_height > window->max_height) ||
        window->anchor > GRACEUI_ANCHOR_BOTTOM_RIGHT || !panel_offset_valid(window->x) ||
        !panel_offset_valid(window->y) || mod->abi_minor < 16) {
      status = GRACEUI_REFUSED; /* and a mod built before ABI 1.16, whose events cannot carry a window's */
    }
    for (i = 0; status == GRACEUI_OK && i < g.panel_count; ++i) {
      const MockPanel* other = &g.panels[i];
      taken = taken || (other->owner == consumer && other->window && strlen(other->key) == window->key_length &&
                        memcmp(other->key, window->key, (size_t)window->key_length) == 0);
    }
    if (taken) {
      status = GRACEUI_REFUSED; /* two windows of a mod by one name would share a place */
    }
    if (status == GRACEUI_OK) {
      GraceUiPanelDesc desc;
      memset(&desc, 0, sizeof desc);
      desc.size = sizeof desc;
      desc.layer = GRACEUI_LAYER_PANEL;
      desc.anchor = window->anchor;
      desc.flags = GRACEUI_PANEL_TAKES_INPUT;
      desc.x = window->x;
      desc.y = window->y;
      desc.width = window->width;
      desc.height = window->height;
      if (mod->panels == GRACEUI_PANELS_PER_MOD || g.panel_count == MOCK_PANEL_IDS) {
        status = GRACEUI_FULL; /* a window counts against the mod's panels */
      } else {
        uint32_t live = 0;
        for (i = 0; i < g.panel_count; ++i) {
          live += g.panels[i].owner != 0;
        }
        if (live == GRACEUI_PANELS_MAX) {
          status = GRACEUI_FULL;
        } else {
          const int resizable = (window->flags & GRACEUI_WINDOW_RESIZABLE) != 0;
          MockPanel* made = &g.panels[g.panel_count++];
          memset(made, 0, sizeof *made);
          made->owner = consumer;
          made->desc = desc;
          made->window = 1;
          made->window_flags = window->flags;
          memcpy(made->key, window->key, (size_t)window->key_length);
          const float least_w = resizable && window->width > 120.0f ? 120.0f : window->width;
          const float least_h = resizable && window->height > 60.0f ? 60.0f : window->height;
          made->min_width = window->min_width != 0.0f ? window->min_width : least_w;
          made->min_height = window->min_height != 0.0f ? window->min_height : least_h;
          made->max_width = window->max_width != 0.0f ? window->max_width : (resizable ? 16384.0f : window->width);
          made->max_height = window->max_height != 0.0f ? window->max_height : (resizable ? 16384.0f : window->height);
          ++mod->panels;
          id = g.panel_count;
          *panel_id = id;
        }
      }
    }
  }
  return record(GRACEUI_MOCK_CREATE_WINDOW, status, consumer, id, window != NULL ? window->flags : 0,
                window != NULL && window->key != NULL ? window->key : NULL,
                window != NULL && window->key != NULL ? within(window->key, window->key_length, 64) : 0);
}

static GraceUiStatus mock_open_window(GraceUiConsumer consumer, uint64_t panel_id, GraceUiInputAnswer* answer) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_OPEN_WINDOW, consumer, &mod, 0);
  if (status == GRACEUI_OK) {
    MockPanel* panel = panel_of(consumer, panel_id);
    if (panel == NULL || !panel->window || answer == NULL || !fits(answer->size, sizeof(GraceUiInputAnswer))) {
      status = GRACEUI_REFUSED;
    } else {
      GraceUiInputAnswer out;
      const uint32_t world = world_flags();
      memset(&out, 0, sizeof out);
      out.size = answer->size;
      if (g.desktop) {
        out.answer = GRACEUI_INPUT_GRANTED; /* the desktop is open: the window joins it */
      } else if (g.holder != 0) {
        const MockMod* holder = mod_of(g.holder);
        out.answer = GRACEUI_INPUT_REFUSED; /* an in-game panel holds input */
        out.holder_kind = GRACEUI_HOLDER_PANEL;
        if (holder != NULL) {
          memcpy(out.holder, holder->id, strlen(holder->id) + 1);
        }
      } else if (g.input_answer == GRACEUI_INPUT_REFUSED) {
        out.answer = GRACEUI_INPUT_REFUSED;
        out.holder_kind = strcmp(g.input_holder_name, "graceui") == 0 ? GRACEUI_HOLDER_MENU : GRACEUI_HOLDER_PANEL;
        memcpy(out.holder, g.input_holder_name, sizeof out.holder);
      } else if (g.input_answer == GRACEUI_INPUT_NOT_NOW ||
                 (world & (GRACEUI_WORLD_DANGER | GRACEUI_WORLD_LOADING | GRACEUI_WORLD_GAME_MENU)) != 0) {
        out.answer = GRACEUI_INPUT_NOT_NOW;
        out.why = g.input_answer == GRACEUI_INPUT_NOT_NOW ? g.input_why
                  : (world & GRACEUI_WORLD_DANGER) != 0   ? GRACEUI_NOT_NOW_DANGER
                  : (world & GRACEUI_WORLD_LOADING) != 0  ? GRACEUI_NOT_NOW_LOADING
                                                          : GRACEUI_NOT_NOW_GAME_MENU;
      } else {
        out.answer = GRACEUI_INPUT_GRANTED;
        g.desktop = 1; /* the desktop opens, the menu behind the window */
        g.focus = 0;
      }
      if (out.answer == GRACEUI_INPUT_GRANTED) {
        if (!panel->open) {
          panel->open = 1;
          panel->shown = 1;
          queue_window(panel, panel_id, GRACEUI_WINDOW_OPENED, 0);
        }
        focus_window(panel_id); /* in front, with the keyboard and the pad */
      }
      memcpy(answer, &out, sizeof out);
    }
  }
  return record(GRACEUI_MOCK_OPEN_WINDOW, status, consumer, panel_id, 0, NULL, 0);
}

/* ---- Pictures (ABI 1.17, D369): captures wait until the test ends them; the store is keys alone. */

static MockMod* mod_of(GraceUiConsumer consumer);
static MockEvent* queue_slot(GraceUiConsumer consumer);

/* 1 if `text` is a picture's key: 1 to 64 of a-z, 0-9, '.', '_' and '-', and no device's name before its first '.'. */
static int valid_picture_key(const char* text, uint64_t length) {
  static const char* const kDevices[] = {"con", "prn", "aux", "nul"};
  uint64_t i;
  uint64_t stem = length;
  if (text == NULL || length == 0 || length > MOCK_PICTURE_KEY_MAX) {
    return 0;
  }
  for (i = 0; i < length; ++i) {
    const char c = text[i];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) {
      return 0;
    }
    if (c == '.' && stem == length) {
      stem = i;
    }
  }
  for (i = 0; i < sizeof kDevices / sizeof kDevices[0]; ++i) {
    if (stem == 3 && memcmp(text, kDevices[i], 3) == 0) {
      return 0;
    }
  }
  if (stem == 4 && (memcmp(text, "com", 3) == 0 || memcmp(text, "lpt", 3) == 0) && text[3] >= '0' && text[3] <= '9') {
    return 0;
  }
  return 1;
}

static int valid_picture_prefix(const char* text, uint64_t length) {
  uint64_t i;
  if (length > MOCK_PICTURE_KEY_MAX || (text == NULL && length != 0)) {
    return 0;
  }
  for (i = 0; i < length; ++i) {
    const char c = text[i];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) {
      return 0;
    }
  }
  return 1;
}

static int crop_whole(const GraceUiCaptureRequest* r) {
  const float least = 1.0f / 16.0f;
  /* NaN fails every comparison, so it is refused too. */
  return r->crop_x >= 0.0f && r->crop_y >= 0.0f && r->crop_w >= least && r->crop_h >= least &&
         r->crop_x + r->crop_w <= 1.001f && r->crop_y + r->crop_h <= 1.001f && r->crop_w <= 1.001f &&
         r->crop_h <= 1.001f;
}

static uint32_t captures_of(GraceUiConsumer consumer) {
  uint32_t i;
  uint32_t count = 0;
  const MockMod* mod = mod_of(consumer);
  for (i = 0; i < g.capture_count; ++i) {
    count += g.captures[i].owner == consumer ? 1u : 0u;
  }
  for (i = 0; i < g.held_count; ++i) {
    count += g.held[i].owner == consumer ? 1u : 0u; /* bytes held, not yet taken (D373) */
  }
  if (mod != NULL) {
    for (i = 0; i < mod->queued; ++i) {
      if (mod->queue[i].event.kind == GRACEUI_EVENT_CAPTURED) {
        uint32_t h;
        int held = 0;
        for (h = 0; h < g.held_count; ++h) {
          held = held || (g.held[h].owner == consumer && g.held[h].ticket == mod->queue[i].event.ticket);
        }
        count += held ? 0u : 1u; /* an unread end whose bytes are held counts once */
      }
    }
  }
  return count;
}

static void queue_capture_end(GraceUiConsumer consumer, uint64_t ticket, uint32_t status, uint32_t width,
                              uint32_t height, uint64_t bytes) {
  MockEvent* slot = queue_slot(consumer);
  if (slot != NULL) {
    slot->event.kind = GRACEUI_EVENT_CAPTURED;
    slot->event.ticket = ticket;
    slot->event.capture_status = status;
    slot->event.picture_width = status == GRACEUI_CAPTURE_OK ? width : 0;
    slot->event.picture_height = status == GRACEUI_CAPTURE_OK ? height : 0;
    slot->event.picture_bytes = status == GRACEUI_CAPTURE_OK ? bytes : 0;
  }
}

static void drop_capture(uint32_t at) {
  memmove(&g.captures[at], &g.captures[at + 1], (g.capture_count - at - 1) * sizeof g.captures[0]);
  --g.capture_count;
}

static GraceUiStatus mock_capture(GraceUiConsumer consumer, const GraceUiCaptureRequest* request, uint64_t* ticket) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_CAPTURE, consumer, &mod, 0);
  uint64_t made = 0;
  uint32_t side = 0;
  if (status == GRACEUI_OK && (request == NULL || ticket == NULL || !fits(request->size, sizeof *request))) {
    status = GRACEUI_REFUSED;
  }
  if (status == GRACEUI_OK && request->size >= sizeof *request && request->reserved118 != 0) {
    status = GRACEUI_REFUSED;
  }
  if (status == GRACEUI_OK && (request->flags & GRACEUI_CAPTURE_BYTES) != 0) {
    /* For its bytes (ABI 1.18, D373): a mod built for 1.18; no key; a side of 64 to 2,048, or 0 for 1,280. */
    const uint32_t asked =
        request->size >= offsetof(GraceUiCaptureRequest, longest_side) + sizeof request->longest_side
            ? request->longest_side
            : 0u;
    side = asked == 0 ? 1280u : asked;
    if (mod->abi_minor < 18 || g.minor < 18 ||
        (request->flags & ~(GRACEUI_CAPTURE_CROP | GRACEUI_CAPTURE_BYTES)) != 0 ||
        side < 64u || side > 2048u || ((request->flags & GRACEUI_CAPTURE_CROP) != 0 && !crop_whole(request))) {
      status = GRACEUI_REFUSED;
    }
  } else if (status == GRACEUI_OK &&
             (mod->abi_minor < 17 || (request->flags & ~(GRACEUI_CAPTURE_CROP | GRACEUI_CAPTURE_PANEL)) != 0 ||
              ((request->flags & GRACEUI_CAPTURE_PANEL) != 0 && (mod->abi_minor < 23 || g.minor < 23)) ||
              !valid_picture_key(request->key, request->key_length) ||
              ((request->flags & GRACEUI_CAPTURE_CROP) != 0 && !crop_whole(request)))) {
    status = GRACEUI_REFUSED;
  }
  if (status == GRACEUI_OK && captures_of(consumer) >= 3) {
    status = GRACEUI_BUSY;
  }
  if (status == GRACEUI_OK && g.capture_count == MOCK_CAPTURES_MAX) {
    status = GRACEUI_BUSY;
  }
  if (status == GRACEUI_OK) {
    MockCapture* c = &g.captures[g.capture_count++];
    memset(c, 0, sizeof *c);
    c->owner = consumer;
    c->ticket = made = ++g.next_ticket;
    if ((request->flags & GRACEUI_CAPTURE_BYTES) != 0) {
      c->bytes = 1;
      c->side = side;
    } else {
      memcpy(c->key, request->key, (size_t)request->key_length);
      c->key[request->key_length] = '\0';
      c->panel = (request->flags & GRACEUI_CAPTURE_PANEL) != 0 ? 1u : 0u;
    }
  }
  if (ticket != NULL) {
    *ticket = made;
  }
  {
    const int keyed = request != NULL && status != GRACEUI_REFUSED && (request->flags & GRACEUI_CAPTURE_BYTES) == 0;
    return record(GRACEUI_MOCK_CAPTURE, status, consumer, made, side, keyed ? request->key : NULL,
                  keyed ? request->key_length : 0);
  }
}

static GraceUiStatus mock_take_capture(GraceUiConsumer consumer, uint64_t ticket, uint8_t* buffer, uint64_t capacity,
                                       uint64_t* length) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_TAKE_CAPTURE, consumer, &mod, 0);
  uint32_t i;
  uint64_t size = 0;
  if (status == GRACEUI_OK && (length == NULL || mod->abi_minor < 18)) {
    status = GRACEUI_REFUSED;
  }
  if (status == GRACEUI_OK) {
    status = GRACEUI_REFUSED; /* not held, unless found */
    for (i = 0; i < g.held_count; ++i) {
      if (g.held[i].owner == consumer && g.held[i].ticket == ticket) {
        size = g.held[i].length;
        if (buffer == NULL || capacity < size) {
          status = GRACEUI_FULL; /* kept */
        } else {
          memcpy(buffer, g.held[i].bytes, (size_t)size);
          free(g.held[i].bytes);
          memmove(&g.held[i], &g.held[i + 1], (g.held_count - i - 1) * sizeof g.held[0]);
          --g.held_count;
          status = GRACEUI_OK;
        }
        break;
      }
    }
  }
  if (length != NULL) {
    *length = size;
  }
  return record(GRACEUI_MOCK_TAKE_CAPTURE, status, consumer, ticket, 0, NULL, 0);
}

static GraceUiStatus mock_set_input_wants(GraceUiConsumer consumer, uint32_t wants) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_SET_INPUT_WANTS, consumer, &mod, 0);
  if (status == GRACEUI_OK && (wants == 0 || (wants & ~7u) != 0)) {
    status = GRACEUI_REFUSED;
  }
  if (status == GRACEUI_OK && g.holder == consumer) {
    g.holder_wants = wants; /* none held: nothing to do, answered OK (its holder's end is in its events) */
    if ((wants & GRACEUI_WANT_MOUSE) == 0) {
      graceui_mock_look(0); /* the mouse is the game's altogether now (D540) */
    }
  }
  return record(GRACEUI_MOCK_SET_INPUT_WANTS, status, consumer, wants, 0, NULL, 0);
}

static GraceUiStatus mock_set_pointer_shape(GraceUiConsumer consumer, uint32_t shape) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_SET_POINTER_SHAPE, consumer, &mod, 0);
  if (status == GRACEUI_OK && shape > GRACEUI_POINTER_RESIZE_NESW) {
    status = GRACEUI_REFUSED;
  }
  if (status == GRACEUI_OK && g.holder == consumer && (g.holder_wants & GRACEUI_WANT_MOUSE) != 0) {
    g.pointer_shape = shape; /* only the holder's, while it takes the mouse, as set_caret's */
  }
  return record(GRACEUI_MOCK_SET_POINTER_SHAPE, status, consumer, shape, 0, NULL, 0);
}

/* Whether `page` is an id in the mod's page data: some "id" key whose value is it. The mock does not parse the pages
 * as GraceUI does: a category of the same id passes too, and browser_only is not weighed. */
static int page_in(const MockMod* mod, const char* page, uint64_t length) {
  uint64_t i;
  if (mod->pages == NULL) {
    return 0;
  }
  for (i = 0; i + 4 <= mod->pages_length; ++i) {
    uint64_t at = i + 4;
    if (memcmp(mod->pages + i, "\"id\"", 4) != 0) {
      continue;
    }
    while (at < mod->pages_length && (mod->pages[at] == ' ' || mod->pages[at] == '\n' || mod->pages[at] == '\t' ||
                                      mod->pages[at] == '\r')) {
      ++at;
    }
    if (at >= mod->pages_length || mod->pages[at] != ':') {
      continue;
    }
    ++at;
    while (at < mod->pages_length && (mod->pages[at] == ' ' || mod->pages[at] == '\n' || mod->pages[at] == '\t' ||
                                      mod->pages[at] == '\r')) {
      ++at;
    }
    if (at + length + 2 <= mod->pages_length && mod->pages[at] == '"' && memcmp(mod->pages + at + 1, page, length) == 0 &&
        mod->pages[at + 1 + length] == '"') {
      return 1;
    }
  }
  return 0;
}

static GraceUiStatus mock_open_page(GraceUiConsumer consumer, const char* page, uint64_t page_length,
                                    GraceUiInputAnswer* answer) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_OPEN_PAGE, consumer, &mod, 0);
  if (status == GRACEUI_OK && (mod->abi_minor < 20 || answer == NULL || !fits(answer->size, sizeof(GraceUiInputAnswer)) ||
                               page == NULL || page_length == 0 || page_length > 64 || !mod->game_view ||
                               !page_in(mod, page, page_length))) {
    status = GRACEUI_REFUSED;
  }
  if (status == GRACEUI_OK) {
    GraceUiInputAnswer out;
    const uint32_t world = world_flags();
    memset(&out, 0, sizeof out);
    out.size = answer->size;
    if (g.holder != 0 && g.holder != consumer) {
      const MockMod* holder = mod_of(g.holder);
      out.answer = GRACEUI_INPUT_REFUSED; /* another mod holds input: never deposed (invariant 17) */
      out.holder_kind = GRACEUI_HOLDER_PANEL;
      if (holder != NULL) {
        memcpy(out.holder, holder->id, strlen(holder->id) + 1);
      }
    } else if (g.holder == 0 && !g.menu_open && g.input_answer == GRACEUI_INPUT_REFUSED) {
      out.answer = GRACEUI_INPUT_REFUSED;
      out.holder_kind = strcmp(g.input_holder_name, "graceui") == 0 ? GRACEUI_HOLDER_MENU : GRACEUI_HOLDER_PANEL;
      memcpy(out.holder, g.input_holder_name, sizeof out.holder);
    } else if (g.input_answer == GRACEUI_INPUT_NOT_NOW ||
               (world & (GRACEUI_WORLD_DANGER | GRACEUI_WORLD_LOADING | GRACEUI_WORLD_GAME_MENU)) != 0) {
      out.answer = GRACEUI_INPUT_NOT_NOW; /* nothing done: the mod's holder kept */
      out.why = g.input_answer == GRACEUI_INPUT_NOT_NOW ? g.input_why
                : (world & GRACEUI_WORLD_DANGER) != 0   ? GRACEUI_NOT_NOW_DANGER
                : (world & GRACEUI_WORLD_LOADING) != 0  ? GRACEUI_NOT_NOW_LOADING
                                                        : GRACEUI_NOT_NOW_GAME_MENU;
    } else {
      out.answer = GRACEUI_INPUT_GRANTED;
      if (g.holder == consumer) {
        end_holder(GRACEUI_CLOSED_OPEN_PAGE); /* its holder handed over, told why */
      }
      g.menu_open = 1;
      memcpy(g.menu_page, page, (size_t)page_length);
      g.menu_page[page_length] = '\0';
    }
    memcpy(answer, &out, answer->size < sizeof out ? answer->size : sizeof out);
  }
  return record(GRACEUI_MOCK_OPEN_PAGE, status, consumer, 0, 0, page, page != NULL && page_length <= 64 ? page_length : 0);
}

/* What the mod is to be told of its picture (ABI 1.23, D434): the newest alone, an older one not polled yet dropped. */
static void tell_picture(MockMod* mod, uint32_t status, uint32_t width, uint32_t height) {
  uint32_t i = 0;
  while (i < mod->queued) {
    if (mod->queue[i].event.kind == GRACEUI_EVENT_PICTURE) {
      free(mod->queue[i].frame);
      memmove(&mod->queue[i], &mod->queue[i + 1], (mod->queued - i - 1) * sizeof mod->queue[0]);
      --mod->queued;
    } else {
      ++i;
    }
  }
  if (status != 0) {
    MockEvent* slot = queue_slot(mod->handle);
    if (slot != NULL) {
      slot->event.kind = GRACEUI_EVENT_PICTURE;
      slot->event.picture_status = status;
      slot->event.picture_width = width;
      slot->event.picture_height = height;
    }
  }
}

static const MockPicture* picture_of(GraceUiConsumer consumer, const char* key) {
  uint32_t i;
  for (i = 0; i < g.picture_count; ++i) {
    if (g.pictures[i].owner == consumer && strcmp(g.pictures[i].key, key) == 0) {
      return &g.pictures[i];
    }
  }
  return NULL;
}

static GraceUiStatus mock_show_picture(GraceUiConsumer consumer, const GraceUiPictureRequest* request,
                                       uint64_t* texture_id) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_SHOW_PICTURE, consumer, &mod, 0);
  uint64_t id = 0;
  uint32_t side = 0;
  uint64_t length = 0;
  if (status == GRACEUI_OK && (request == NULL || texture_id == NULL || !fits(request->size, sizeof *request) ||
                               mod->abi_minor < 23)) {
    status = GRACEUI_REFUSED;
  }
  if (status == GRACEUI_OK) {
    side = request->longest_side;
    length = request->key_length;
    if ((side != 0 && (side < 16u || side > 512u)) ||
        (length != 0 && !valid_picture_key(request->key, length))) {
      status = GRACEUI_REFUSED;
      length = 0;
    }
  }
  if (status == GRACEUI_OK && length != 0 && !mod->picture_place) {
    uint32_t i;
    uint32_t taken = 0;
    for (i = 0; i < g.mod_count; ++i) {
      taken += g.mods[i].connected && g.mods[i].picture_place ? 1u : 0u;
    }
    if (taken >= MOCK_SHOWN_MAX) {
      status = GRACEUI_FULL;
    } else {
      mod->picture_place = 1;
    }
  }
  if (status == GRACEUI_OK) {
    mod->picture_key[0] = '\0'; /* the one before goes at once, and its word if it was not polled */
    tell_picture(mod, 0, 0, 0);
    if (length != 0) {
      const MockPicture* p;
      char key[MOCK_PICTURE_KEY_MAX + 1];
      memcpy(key, request->key, (size_t)length);
      key[length] = '\0';
      p = picture_of(consumer, key);
      if (mod->pictures_off) {
        tell_picture(mod, GRACEUI_PICTURE_OFF, 0, 0);
      } else if (p == NULL || !p->panel) {
        tell_picture(mod, GRACEUI_PICTURE_NOT_THERE, 0, 0);
      } else {
        const uint32_t longer = p->width > p->height ? p->width : p->height;
        const uint32_t most = side == 0 || side > longer ? longer : side;
        memcpy(mod->picture_key, key, sizeof key);
        const uint32_t width = (p->width * most + longer / 2) / longer;
        const uint32_t height = (p->height * most + longer / 2) / longer;
        tell_picture(mod, GRACEUI_PICTURE_READY, width != 0 ? width : 1u, height != 0 ? height : 1u);
      }
    }
    id = mod->picture_place ? MOCK_PICTURE_TEXTURE + (uint64_t)(mod - g.mods) : 0;
  }
  if (texture_id != NULL) {
    *texture_id = id;
  }
  return record(GRACEUI_MOCK_SHOW_PICTURE, status, consumer, id, side, length != 0 ? request->key : NULL, length);
}

/* The picture shown goes, forgotten or turned off: told gone, or `unread` while its ready is not polled yet. */
static void picture_goes(MockMod* mod, uint32_t unread) {
  uint32_t i;
  uint32_t knows = 1;
  if (mod->picture_key[0] == '\0') {
    return;
  }
  for (i = 0; i < mod->queued; ++i) {
    knows = mod->queue[i].event.kind == GRACEUI_EVENT_PICTURE ? 0u : knows;
  }
  mod->picture_key[0] = '\0';
  tell_picture(mod, knows ? GRACEUI_PICTURE_GONE : unread, 0, 0);
}

int graceui_mock_keep_picture(GraceUiConsumer consumer, const char* key, uint32_t width, uint32_t height, int panel) {
  uint32_t j;
  ensure_ready();
  if (key == NULL || !valid_picture_key(key, strlen(key)) || width == 0 || height == 0) {
    return 0;
  }
  for (j = 0; j < g.picture_count; ++j) {
    if (g.pictures[j].owner == consumer && strcmp(g.pictures[j].key, key) == 0) {
      break; /* replaced */
    }
  }
  if (j == MOCK_PICTURES_MAX) {
    return 0;
  }
  g.pictures[j].owner = consumer;
  memcpy(g.pictures[j].key, key, strlen(key) + 1);
  g.pictures[j].width = width;
  g.pictures[j].height = height;
  g.pictures[j].panel = panel ? 1u : 0u;
  g.picture_count += j == g.picture_count ? 1u : 0u;
  return 1;
}

void graceui_mock_set_pictures_off(GraceUiConsumer consumer, int off) {
  MockMod* mod;
  ensure_ready();
  mod = mod_of(consumer);
  if (mod != NULL) {
    mod->pictures_off = off ? 1u : 0u;
    if (off) {
      picture_goes(mod, GRACEUI_PICTURE_OFF);
    }
  }
}

const char* graceui_mock_shown_picture(GraceUiConsumer consumer) {
  const MockMod* mod;
  ensure_ready();
  mod = mod_of(consumer);
  return mod != NULL ? mod->picture_key : "";
}

static GraceUiStatus mock_forget_pictures(GraceUiConsumer consumer, const char* prefix, uint64_t prefix_length) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_FORGET_PICTURES, consumer, &mod, 0);
  if (status == GRACEUI_OK && !valid_picture_prefix(prefix, prefix_length)) {
    status = GRACEUI_REFUSED;
  }
  if (status == GRACEUI_OK) {
    uint32_t i = 0;
    while (i < g.picture_count) {
      if (g.pictures[i].owner == consumer && strncmp(g.pictures[i].key, prefix != NULL ? prefix : "",
                                                     (size_t)prefix_length) == 0) {
        memmove(&g.pictures[i], &g.pictures[i + 1], (g.picture_count - i - 1) * sizeof g.pictures[0]);
        --g.picture_count;
      } else {
        ++i;
      }
    }
    i = 0;
    while (i < g.capture_count) {
      if (g.captures[i].owner == consumer && !g.captures[i].bytes && /* a bytes capture keeps nothing (D373) */
          strncmp(g.captures[i].key, prefix != NULL ? prefix : "", (size_t)prefix_length) == 0) {
        queue_capture_end(consumer, g.captures[i].ticket, GRACEUI_CAPTURE_FAILED, 0, 0, 0);
        drop_capture(i);
      } else {
        ++i;
      }
    }
    if (strncmp(mod->picture_key, prefix != NULL ? prefix : "", (size_t)prefix_length) == 0) {
      picture_goes(mod, GRACEUI_PICTURE_NOT_THERE); /* the one it shows (ABI 1.23, D434) */
    }
  }
  return record(GRACEUI_MOCK_FORGET_PICTURES, status, consumer, 0, 0, prefix, prefix != NULL ? prefix_length : 0);
}

int graceui_mock_end_capture_bytes(uint64_t ticket, uint32_t width, uint32_t height, const uint8_t* bytes,
                                   uint64_t length) {
  uint32_t i;
  ensure_ready();
  if (bytes == NULL || length == 0 || g.held_count == MOCK_CAPTURES_MAX) {
    return 0;
  }
  for (i = 0; i < g.capture_count; ++i) {
    if (g.captures[i].ticket == ticket && g.captures[i].bytes) {
      const MockCapture c = g.captures[i];
      uint8_t* copy = malloc((size_t)length);
      if (copy == NULL) {
        return 0;
      }
      memcpy(copy, bytes, (size_t)length);
      drop_capture(i);
      g.held[g.held_count].owner = c.owner;
      g.held[g.held_count].ticket = ticket;
      g.held[g.held_count].bytes = copy;
      g.held[g.held_count].length = length;
      ++g.held_count;
      queue_capture_end(c.owner, ticket, GRACEUI_CAPTURE_OK, width, height, length);
      return 1;
    }
  }
  return 0;
}

uint32_t graceui_mock_expire_bytes(void) {
  uint32_t i;
  const uint32_t count = g.held_count;
  for (i = 0; i < g.held_count; ++i) {
    free(g.held[i].bytes);
  }
  g.held_count = 0;
  return count;
}

int graceui_mock_end_capture(uint64_t ticket, uint32_t status, uint32_t width, uint32_t height) {
  uint32_t i;
  ensure_ready();
  if (status < GRACEUI_CAPTURE_OK || status > GRACEUI_CAPTURE_OFF) {
    return 0;
  }
  for (i = 0; i < g.capture_count; ++i) {
    if (g.captures[i].ticket == ticket) {
      const MockCapture c = g.captures[i];
      if (c.bytes && status == GRACEUI_CAPTURE_OK) {
        return 0; /* a bytes capture ends ok with its bytes: graceui_mock_end_capture_bytes */
      }
      drop_capture(i);
      if (status == GRACEUI_CAPTURE_OK) {
        (void)graceui_mock_keep_picture(c.owner, c.key, width != 0 ? width : 1u, height != 0 ? height : 1u,
                                        c.panel != 0);
      }
      queue_capture_end(c.owner, ticket, status, width, height, 0);
      return 1;
    }
  }
  return 0;
}

uint32_t graceui_mock_captures_waiting(GraceUiConsumer consumer, uint64_t* out, uint32_t capacity) {
  uint32_t i;
  uint32_t count = 0;
  ensure_ready();
  for (i = 0; i < g.capture_count; ++i) {
    if (g.captures[i].owner == consumer) {
      if (out != NULL && count < capacity) {
        out[count] = g.captures[i].ticket;
      }
      ++count;
    }
  }
  return count;
}

int graceui_mock_has_picture(GraceUiConsumer consumer, const char* key) {
  uint32_t i;
  ensure_ready();
  for (i = 0; key != NULL && i < g.picture_count; ++i) {
    if (g.pictures[i].owner == consumer && strcmp(g.pictures[i].key, key) == 0) {
      return 1;
    }
  }
  return 0;
}

uint32_t graceui_mock_pictures(GraceUiConsumer consumer) {
  uint32_t i;
  uint32_t count = 0;
  ensure_ready();
  for (i = 0; i < g.picture_count; ++i) {
    count += g.pictures[i].owner == consumer ? 1u : 0u;
  }
  return count;
}

static GraceUiStatus mock_browser_view(GraceUiConsumer consumer, GraceUiBrowserView* view) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_BROWSER_VIEW, consumer, &mod, 0);
  if (status == GRACEUI_OK && (view == NULL || !fits(view->size, sizeof(GraceUiBrowserView)))) {
    status = GRACEUI_REFUSED;
  }
  if (status == GRACEUI_OK) {
    GraceUiBrowserView out = g.view;
    out.size = view->size;
    out.serve_only = g.serve_only;
    memcpy(view, &out, view->size < sizeof out ? view->size : sizeof out);
  }
  record(GRACEUI_MOCK_BROWSER_VIEW, status, consumer, 0, 0, NULL, 0);
  return status;
}

static GraceUiStatus mock_stop_serving(GraceUiConsumer consumer) {
  MockMod* mod;
  GraceUiStatus status = gate(GRACEUI_MOCK_STOP_SERVING, consumer, &mod, 0);
  if (status == GRACEUI_OK && !g.serve_only) {
    status = GRACEUI_REFUSED; /* the game's GraceUI serves every mod's pages */
  }
  if (status == GRACEUI_OK) {
    g.inactive = GRACEUI_INACTIVE_STOPPED;
    g.view.port = 0;
    g.view.tabs = 0;
  }
  record(GRACEUI_MOCK_STOP_SERVING, status, consumer, 0, 0, NULL, 0);
  return status;
}

static uint32_t size_for_minor(uint32_t minor) {
  if (minor == 0) return (uint32_t)offsetof(GraceUiApi1, set_caret);
  if (minor <= 3) return (uint32_t)offsetof(GraceUiApi1, describe_hotkey);
  if (minor == 4) return (uint32_t)offsetof(GraceUiApi1, wake_event);
  if (minor <= 7) return (uint32_t)offsetof(GraceUiApi1, set_on_present);
  if (minor <= 9) return (uint32_t)offsetof(GraceUiApi1, pad_keyboard);
  if (minor == 10) return (uint32_t)offsetof(GraceUiApi1, set_hotkey_enabled);
  if (minor == 11) return (uint32_t)offsetof(GraceUiApi1, answer_tile);
  if (minor <= 14) return (uint32_t)offsetof(GraceUiApi1, set_panel_bounds);
  if (minor == 15) return (uint32_t)offsetof(GraceUiApi1, create_window);
  if (minor == 16) return (uint32_t)offsetof(GraceUiApi1, capture);
  if (minor == 17) return (uint32_t)offsetof(GraceUiApi1, take_capture);
  if (minor == 18) return (uint32_t)offsetof(GraceUiApi1, set_input_wants);
  if (minor == 19) return (uint32_t)offsetof(GraceUiApi1, open_page);
  if (minor <= 21) return (uint32_t)offsetof(GraceUiApi1, browser_view);
  if (minor == 22) return (uint32_t)offsetof(GraceUiApi1, show_picture);
  if (minor == 23) return (uint32_t)offsetof(GraceUiApi1, answer_file);
  if (minor <= 26) return (uint32_t)offsetof(GraceUiApi1, set_panel_place);
  if (minor == 27) return (uint32_t)offsetof(GraceUiApi1, set_list_pictures);
  if (minor == 28) return (uint32_t)offsetof(GraceUiApi1, tap_list);
  if (minor <= 30) return (uint32_t)offsetof(GraceUiApi1, set_pointer_list);
  return (uint32_t)sizeof(GraceUiApi1);
}

static void caps_for_minor(void) {
  size_t at = 0;
  size_t i;
  g.caps[0] = '\0';
  for (i = 0; i < sizeof kCaps / sizeof kCaps[0]; ++i) {
    size_t length = strlen(kCaps[i].name);
    if (kCaps[i].minor > g.minor || at + length + 2 > sizeof g.caps) {
      continue;
    }
    if (at != 0) {
      g.caps[at++] = ' ';
    }
    memcpy(g.caps + at, kCaps[i].name, length + 1);
    at += length;
  }
}

static void build_table(void) {
  GraceUiApi1* t = &g.table;
  memset(t, 0, sizeof *t);
  t->size = size_for_minor(g.minor);
  t->abi_minor = g.minor;
  t->graceui_version = g.version;
  t->has_cap = mock_has_cap;
  t->connect = mock_connect;
  t->disconnect = mock_disconnect;
  t->register_pages = mock_register_pages;
  t->publish = mock_publish;
  t->poll = mock_poll;
  t->answer = mock_answer;
  t->register_texture = mock_register_texture;
  t->register_face = mock_register_face;
  t->glyph_table = mock_glyph_table;
  t->create_panel = mock_create_panel;
  t->submit = mock_submit;
  t->show_panel = mock_show_panel;
  t->hide_panel = mock_hide_panel;
  t->request_input = mock_request_input;
  t->release_input = mock_release_input;
  t->register_hotkey = mock_register_hotkey;
  t->notice = mock_notice;
  t->set_world_state = mock_set_world_state;
  t->log = mock_log;
  if (g.minor >= 1) t->set_caret = mock_set_caret;
  if (g.minor >= 4) t->describe_hotkey = mock_describe_hotkey;
  if (g.minor >= 5) t->wake_event = mock_wake_event;
  if (g.minor >= 8) t->set_on_present = mock_set_on_present;
  if (g.minor >= 10) t->pad_keyboard = mock_pad_keyboard;
  if (g.minor >= 11) t->set_hotkey_enabled = mock_set_hotkey_enabled;
  if (g.minor >= 12) t->answer_tile = mock_answer_tile;
  if (g.minor >= 15) t->set_panel_bounds = mock_set_panel_bounds;
  if (g.minor >= 16) {
    t->create_window = mock_create_window;
    t->open_window = mock_open_window;
  }
  if (g.minor >= 18) t->take_capture = mock_take_capture;
  if (g.minor >= 19) {
    t->set_input_wants = mock_set_input_wants;
    t->set_pointer_shape = mock_set_pointer_shape;
  }
  if (g.minor >= 20) t->open_page = mock_open_page;
  if (g.minor >= 22) {
    t->browser_view = mock_browser_view;
    t->stop_serving = mock_stop_serving;
  }
  if (g.minor >= 23) t->show_picture = mock_show_picture;
  if (g.minor >= 24) t->answer_file = mock_answer_file;
  if (g.minor >= 27) {
    t->set_panel_place = mock_set_panel_place;
    t->set_panel_list = mock_set_panel_list;
  }
  if (g.minor >= 28) t->set_list_pictures = mock_set_list_pictures;
  if (g.minor >= 29) {
    t->tap_list = mock_tap_list;
    t->hold_back_player = mock_hold_back_player;
  }
  if (g.minor >= 31) t->set_pointer_list = mock_set_pointer_list;
  if (g.minor >= 17) {
    t->capture = mock_capture;
    t->forget_pictures = mock_forget_pictures;
  }
}

/* ---- The mock's own calls. */

static void drop_smaller(void) {
  uint32_t i;
  for (i = 0; i < 3; ++i) {
    free(g.smaller_glyphs[i]);
    free(g.smaller_pairs[i]);
    g.smaller_glyphs[i] = NULL;
    g.smaller_pairs[i] = NULL;
    memset(&g.smaller[i], 0, sizeof g.smaller[i]);
  }
}

/* The test's table at 0.71, 0.5 and 0.35 of its size, each measure in proportion, as GraceUI's are. */
static void make_smaller(void) {
  static const float share[3] = {0.71f, 0.5f, 0.35f};
  uint32_t i;
  uint32_t k;
  for (i = 0; i < 3; ++i) {
    const float times = share[i];
    GraceUiGlyphTable* out = &g.smaller[i];
    GraceUiGlyph* glyphs = NULL;
    GraceUiPair* pairs = NULL;
    *out = g.glyphs;
    out->pixel_height *= times;
    out->ascent *= times;
    out->descent *= times;
    out->line_gap *= times;
    if (out->glyphs != NULL && out->glyph_count != 0) {
      glyphs = malloc(sizeof *glyphs * out->glyph_count);
    }
    for (k = 0; glyphs != NULL && k < out->glyph_count; ++k) {
      glyphs[k] = out->glyphs[k];
      glyphs[k].advance *= times;
      glyphs[k].x0 *= times;
      glyphs[k].y0 *= times;
      glyphs[k].x1 *= times;
      glyphs[k].y1 *= times;
    }
    if (out->pairs != NULL && out->pair_count != 0) {
      pairs = malloc(sizeof *pairs * out->pair_count);
    }
    for (k = 0; pairs != NULL && k < out->pair_count; ++k) {
      pairs[k] = out->pairs[k];
      pairs[k].room *= times;
    }
    out->glyph_count = glyphs != NULL ? out->glyph_count : 0;
    out->glyphs = g.smaller_glyphs[i] = glyphs;
    out->pair_count = pairs != NULL ? out->pair_count : 0;
    out->pairs = g.smaller_pairs[i] = pairs;
  }
}

void graceui_mock_reset(void) {
  uint32_t i;
  size_t c;
  drop_smaller();
  for (i = 0; i < g.panel_count; ++i) {
    free(g.panels[i].list);
  }
  for (i = 0; i < g.mod_count; ++i) {
    drop_queue(&g.mods[i]);
  }
  for (i = 0; i < g.reply_count; ++i) {
    free(g.replies[i].frame);
    free(g.replies[i].tile_bytes);
    free(g.replies[i].file_name);
    free(g.replies[i].file_bytes);
  }
  for (c = 0; c < g.call_count; ++c) {
    free(g.chunks[c / MOCK_CALLS_PER_CHUNK][c % MOCK_CALLS_PER_CHUNK].text);
  }
  for (c = 0; c < MOCK_CHUNKS_MAX && g.chunks[c] != NULL; ++c) {
    free(g.chunks[c]);
  }
  for (i = 0; i < g.held_count; ++i) {
    free(g.held[i].bytes);
  }
  memset(&g, 0, sizeof g);
  g.version = default_version();
  g.minor = GRACEUI_ABI1_MINOR;
  caps_for_minor();
  g.input_answer = GRACEUI_INPUT_GRANTED;
  g.view.idle_ms = GRACEUI_NO_TAB_YET;
  g.ready = 1;
  build_table();
}

const GraceUiApi1* graceui_mock_api(void) {
  ensure_ready();
  return &g.table;
}

void graceui_mock_set_version(uint32_t version) {
  ensure_ready();
  g.version = version;
  build_table();
}

void graceui_mock_set_minor(uint32_t minor) {
  ensure_ready();
  g.minor = minor > GRACEUI_ABI1_MINOR ? GRACEUI_ABI1_MINOR : minor;
  g.version = kVersionOfMinor[g.minor];
  if (!g.caps_set) {
    caps_for_minor();
  }
  build_table();
}

void graceui_mock_set_caps(const char* caps) {
  ensure_ready();
  if (caps == NULL) {
    g.caps_set = 0;
    caps_for_minor();
  } else {
    size_t length = strlen(caps);
    if (length >= sizeof g.caps) {
      length = sizeof g.caps - 1;
    }
    memcpy(g.caps, caps, length);
    g.caps[length] = '\0';
    g.caps_set = 1;
  }
}

void graceui_mock_set_inactive(uint32_t reason) {
  ensure_ready();
  g.inactive = reason;
}

void graceui_mock_set_serve_only(uint32_t on) {
  ensure_ready();
  g.serve_only = on != 0;
}

void graceui_mock_set_browser_view(uint32_t port, uint32_t tabs, uint64_t idle_ms) {
  ensure_ready();
  g.view.port = port;
  g.view.tabs = tabs;
  g.view.idle_ms = idle_ms;
}

void graceui_mock_fail_next(uint32_t slot, GraceUiStatus status) {
  ensure_ready();
  if (slot >= 1 && slot < GRACEUI_MOCK_SLOTS) {
    g.failing[slot] = 1;
    g.fail_next[slot] = status;
  }
}

void graceui_mock_set_input_answer(uint32_t answer, uint32_t why, const char* holder) {
  ensure_ready();
  g.input_answer = answer;
  g.input_why = why;
  memset(g.input_holder_name, 0, sizeof g.input_holder_name);
  if (holder != NULL) {
    size_t length = strlen(holder);
    memcpy(g.input_holder_name, holder, length < sizeof g.input_holder_name ? length : sizeof g.input_holder_name - 1);
  }
}

void graceui_mock_set_glyph_table(const GraceUiGlyphTable* table) {
  ensure_ready();
  g.warmed_up = table != NULL;
  drop_smaller();
  if (table != NULL) {
    g.glyphs = *table;
    make_smaller();
  }
}

static MockEvent* queue_slot(GraceUiConsumer consumer) {
  MockMod* mod;
  ensure_ready();
  mod = mod_of(consumer);
  if (mod == NULL || mod->queued == MOCK_QUEUE_MAX) {
    return NULL;
  }
  memset(&mod->queue[mod->queued], 0, sizeof mod->queue[0]);
  return &mod->queue[mod->queued++];
}

static void queue_ended(GraceUiConsumer consumer, uint32_t why) {
  MockEvent* slot = queue_slot(consumer);
  if (slot != NULL) {
    slot->event.kind = GRACEUI_EVENT_INPUT_ENDED;
    slot->event.why = why;
  }
}

int graceui_mock_push_hotkey(GraceUiConsumer consumer, uint32_t hotkey_id, uint32_t count) {
  MockEvent* slot;
  if (count == 0 || hotkey_of(consumer, hotkey_id) == NULL) {
    return 0;
  }
  slot = queue_slot(consumer);
  if (slot == NULL) {
    return 0;
  }
  slot->event.kind = GRACEUI_EVENT_HOTKEY;
  slot->event.hotkey_id = hotkey_id;
  slot->event.count = count;
  slot->event.hotkey_by = GRACEUI_HOTKEY_BY_KEY;
  return 1;
}

int graceui_mock_release_hotkey(GraceUiConsumer consumer, uint32_t hotkey_id) {
  MockEvent* slot = hotkey_of(consumer, hotkey_id) != NULL ? queue_slot(consumer) : NULL;
  if (slot == NULL) {
    return 0;
  }
  slot->event.kind = GRACEUI_EVENT_HOTKEY_RELEASED;
  slot->event.hotkey_id = hotkey_id;
  return 1;
}

/* Whether the mouse reaches the list on `panel_id` beside its mod's holder (ABI 1.31, D549). */
static int pointed(uint64_t panel_id) {
  const MockMod* mod = mod_of(g.holder);
  return mod != NULL && mod->pointer_list == panel_id && g.holder_panel != panel_id && !g.holder_modal &&
         g.panels[panel_id - 1].shown && (g.holder_wants & GRACEUI_WANT_MOUSE) != 0;
}

/* Whether the list on `panel_id` could tell its mod `what`: its holder's, though never that it was gone back from while
 * the holder has the mouse alone, without a key or a pad's button to go back with (D550); or one beside the holder's. */
static int can_choose(uint64_t panel_id, uint32_t what) {
  const int back = what == GRACEUI_LIST_BACK;
  if (g.holder_panel == panel_id && g.holder_events) {
    return !back || (g.holder_wants & (GRACEUI_WANT_KEYBOARD | GRACEUI_WANT_PAD)) != 0;
  }
  return !back && pointed(panel_id);
}

/* A JSON string from its opening quote: where it ends, past the closing one, or NULL. */
static const char* past_string(const char* at) {
  for (++at; *at != '\0'; ++at) {
    if (*at == '\\' && at[1] != '\0') {
      ++at;
    } else if (*at == '"') {
      return at + 1;
    }
  }
  return NULL;
}

static const char* past_space(const char* at) {
  while (*at == ' ' || *at == '\t' || *at == '\r' || *at == '\n') ++at;
  return at;
}

static int is_word(const char* from, const char* to, const char* word) {
  return (size_t)(to - from) == strlen(word) + 2 && strncmp(from + 1, word, strlen(word)) == 0;
}

/* Whether a press of row `id` of `list` is one of its button: the list's own "press" says something, and the row is there
 * and can be pressed. Members are told by how deep they stand: the list's at 1, a row's at 3. */
static int list_presses(const char* list, const char* id) {
  const char* at = list;
  int depth = 0;
  int rows = 0;    /* within the list's "rows" */
  int button = 0;  /* its "press" is a text that isn't empty */
  int its = 0;     /* this row is `id` */
  int never = 0;   /* and can't be pressed */
  int pressed = 0;
  while (at != NULL && *at != '\0') {
    if (*at == '{' || *at == '[') {
      its = ++depth == 3 ? 0 : its;
      never = depth == 3 ? 0 : never;
      ++at;
    } else if (*at == '}' || *at == ']') {
      pressed = pressed || (depth == 3 && rows && its && !never);
      rows = depth == 2 ? 0 : rows;
      --depth;
      ++at;
    } else if (*at == '"') {
      const char* const name = at;
      const char* const name_end = past_string(at);
      const char* value = name_end != NULL ? past_space(name_end) : NULL;
      if (value == NULL || *value != ':') {
        at = name_end; /* a value, in an array */
        continue;
      }
      value = past_space(value + 1);
      if (depth == 1 && is_word(name, name_end, "press")) button = *value == '"' && value[1] != '"';
      if (depth == 1 && is_word(name, name_end, "rows")) rows = 1;
      if (depth == 3 && is_word(name, name_end, "press")) never = never || strncmp(value, "false", 5) == 0;
      if (depth == 3 && is_word(name, name_end, "off")) never = never || strncmp(value, "true", 4) == 0;
      if (depth == 3 && *value == '"' && is_word(name, name_end, "id")) {
        const char* const end = past_string(value);
        its = end != NULL && is_word(value, end, id);
      }
      at = *value == '"' ? past_string(value) : value;
    } else {
      ++at;
    }
  }
  return button && pressed;
}

int graceui_mock_choose(uint64_t panel_id, uint32_t what, const char* id) {
  MockEvent* slot;
  if (panel_id == 0 || panel_id > g.panel_count || g.panels[panel_id - 1].list == NULL || g.holder == 0 ||
      what < GRACEUI_LIST_ROW || what > GRACEUI_LIST_BACK || !can_choose(panel_id, what)) {
    return 0;
  }
  slot = queue_slot(g.holder);
  if (slot == NULL) {
    return 0;
  }
  slot->event.kind = GRACEUI_EVENT_LIST;
  slot->event.panel_id = panel_id;
  slot->event.list_event = what;
  if (what == GRACEUI_LIST_ROW && id != NULL && list_presses(g.panels[panel_id - 1].list, id)) {
    const MockMod* mod = mod_of(g.holder);
    g.press_owner = 0; /* an earlier press, of whosever button, goes for nothing more */
    if (mod != NULL && mod->names_goods && mod->goods_allowed) {
      g.press_owner = g.holder; /* the player's own press of the list's button (D556) */
      g.press_choices = 2;
    }
  }
  slot->frame_length = what == GRACEUI_LIST_BACK || id == NULL ? 0 : strlen(id);
  slot->frame = slot->frame_length != 0 ? copy_text(id, slot->frame_length) : NULL;
  return 1;
}

int graceui_mock_look(int on) {
  MockEvent* slot;
  const uint32_t turning = on ? 1u : 0u;
  ensure_ready();
  if (g.holder == 0 || (turning && (!g.may_look || (g.holder_wants & GRACEUI_WANT_MOUSE) == 0))) {
    return 0;
  }
  if (g.looking == turning) {
    return 1;
  }
  g.looking = turning;
  slot = g.holder_events ? queue_slot(g.holder) : NULL;
  if (slot != NULL) {
    slot->event.kind = GRACEUI_EVENT_LOOK;
    slot->event.pressed = turning;
  }
  return 1;
}

void graceui_mock_allow_taps(GraceUiConsumer consumer, int on) {
  MockMod* mod;
  ensure_ready();
  mod = mod_of(consumer);
  if (mod != NULL) {
    mod->taps_allowed = on ? 1u : 0u;
  }
}

void graceui_mock_allow_goods(GraceUiConsumer consumer, int on) {
  MockMod* mod;
  ensure_ready();
  mod = mod_of(consumer);
  if (mod != NULL) {
    if (!on && mod->goods_allowed) { /* the switch ends what goes on, as GraceUI's does */
      g.press_owner = press_goes(consumer) ? 0 : g.press_owner;
      g.held_back = 0;
      graceui_mock_end_tap(g.tap_ticket, GRACEUI_TAP_END_STOPPED);
    }
    mod->goods_allowed = on ? 1u : 0u;
  }
}

void graceui_mock_end_press(void) {
  ensure_ready();
  g.press_owner = 0;
}

void graceui_mock_player_holds_a_key(int held) {
  ensure_ready();
  g.player_key = held ? 1u : 0u;
  if (held && g.press_owner != 0 && !tap_covered(g.press_owner)) {
    g.press_owner = 0; /* it reaches the game: what the player's press went for is over (D556) */
  }
}

uint64_t graceui_mock_tap(uint32_t* action, uint32_t* key, GraceUiConsumer* consumer) {
  ensure_ready();
  if (action != NULL) *action = g.tap_ticket != 0 ? g.tap_action : 0;
  if (key != NULL) *key = g.tap_ticket != 0 ? g.tap_pressed : 0;
  if (consumer != NULL) *consumer = g.tap_ticket != 0 ? g.tap_owner : 0;
  return g.tap_ticket;
}

int graceui_mock_end_tap(uint64_t ticket, uint32_t how) {
  MockEvent* slot;
  if (ticket == 0 || ticket != g.tap_ticket || how < GRACEUI_TAP_END_GIVEN || how > GRACEUI_TAP_END_STOPPED) {
    return 0;
  }
  if (tap_decides(g.tap_action) && g.held_back == g.tap_owner) {
    g.held_back = 0;
  }
  g.tap_ticket = 0;
  if (how != GRACEUI_TAP_END_GIVEN && press_goes(g.tap_owner)) {
    g.press_owner = 0; /* whatever ends one early ends all that the press went for (D556) */
  }
  slot = queue_slot(g.tap_owner);
  if (slot != NULL) {
    slot->event.kind = GRACEUI_EVENT_TAP;
    slot->event.ticket = ticket;
    slot->event.tap_end = how;
  }
  return 1;
}

GraceUiConsumer graceui_mock_held_back(void) {
  ensure_ready();
  return g.held_back;
}

void graceui_mock_end_hold_back(void) {
  ensure_ready();
  g.held_back = 0;
}

uint64_t graceui_mock_push_frame(GraceUiConsumer consumer, uint32_t kind, const char* frame) {
  MockEvent* slot;
  uint64_t reply = 1;
  if (frame == NULL || (kind != GRACEUI_EVENT_WATCHED && kind != GRACEUI_EVENT_UNWATCHED &&
                        kind != GRACEUI_EVENT_COMMAND)) {
    return 0;
  }
  if (kind == GRACEUI_EVENT_COMMAND && g.reply_count == MOCK_REPLIES_MAX) {
    return 0;
  }
  slot = queue_slot(consumer);
  if (slot == NULL) {
    return 0;
  }
  slot->event.kind = kind;
  slot->frame_length = strlen(frame);
  slot->frame = copy_text(frame, slot->frame_length);
  if (kind == GRACEUI_EVENT_COMMAND) {
    MockReply* made = &g.replies[g.reply_count++];
    memset(made, 0, sizeof *made);
    made->owner = consumer;
    reply = g.reply_count + 1; /* 2, 3, ...: 0 is none and 1 a watch's answer */
    slot->event.reply = reply;
  }
  return reply;
}

/* 1 if `text` is a map's name as the tile route takes it: 1 to 64 of a-z, 0-9, '.', '_' and '-', not "." or "..". */
static int map_name(const char* text) {
  size_t length = text != NULL ? strlen(text) : 0;
  size_t i;
  if (length == 0 || length > 64 || strcmp(text, ".") == 0 || strcmp(text, "..") == 0) {
    return 0;
  }
  for (i = 0; i < length; ++i) {
    char c = text[i];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-')) {
      return 0;
    }
  }
  return 1;
}

uint64_t graceui_mock_push_tile(GraceUiConsumer consumer, const char* map, const char* kind, uint32_t rev,
                                uint32_t level, uint32_t x, uint32_t y) {
  MockEvent* slot;
  MockMod* mod;
  MockReply* made;
  char frame[256];
  int height;
  int written;
  ensure_ready();
  mod = mod_of(consumer);
  height = kind != NULL && strcmp(kind, "height") == 0;
  if (mod == NULL || mod->abi_minor < 12 || !map_name(map) || kind == NULL ||
      (!height && strcmp(kind, "image") != 0) || g.reply_count == MOCK_REPLIES_MAX) {
    return 0; /* GraceUI asks only a mod built for ABI 1.12, whose space declares the map */
  }
  written = snprintf(frame, sizeof frame,
                     "{\"v\":1,\"t\":\"tile\",\"space\":\"%s\",\"map\":\"%s\",\"kind\":\"%s\",\"rev\":%lu,"
                     "\"level\":%lu,\"x\":%lu,\"y\":%lu}",
                     mod->id, map, kind, (unsigned long)rev, (unsigned long)level, (unsigned long)x, (unsigned long)y);
  if (written < 0 || (size_t)written >= sizeof frame) {
    return 0;
  }
  slot = queue_slot(consumer);
  if (slot == NULL) {
    return 0;
  }
  slot->event.kind = GRACEUI_EVENT_TILE;
  slot->frame_length = (uint64_t)written;
  slot->frame = copy_text(frame, slot->frame_length);
  made = &g.replies[g.reply_count++];
  memset(made, 0, sizeof *made);
  made->owner = consumer;
  made->tile = 1;
  made->tile_length = height ? GRACEUI_TILE_HEIGHT_LENGTH : GRACEUI_TILE_IMAGE_LENGTH;
  slot->event.reply = g.reply_count + 1;
  return slot->event.reply;
}

int graceui_mock_time_out_tile(uint64_t reply) {
  MockReply* known = reply >= 2 && reply - 2 < g.reply_count ? &g.replies[reply - 2] : NULL;
  if (known == NULL || !known->tile || known->answered) {
    return 0;
  }
  known->timed_out = 1;
  return 1;
}

int graceui_mock_tile_answer(uint64_t reply, uint32_t* status, const uint8_t** bytes, uint64_t* length) {
  const MockReply* known = reply >= 2 && reply - 2 < g.reply_count ? &g.replies[reply - 2] : NULL;
  if (known == NULL || !known->tile || !known->answered || known->tile_status == 0) {
    return 0;
  }
  if (status != NULL) *status = known->tile_status;
  if (bytes != NULL) *bytes = known->tile_bytes;
  if (length != NULL) *length = known->tile_bytes_length;
  return 1;
}

int graceui_mock_push_event(GraceUiConsumer consumer, const GraceUiEvent* event) {
  MockEvent* slot;
  uint32_t size;
  if (event == NULL || !fits(event->size, offsetof(GraceUiEvent, hotkey_id)) || event->kind == GRACEUI_EVENT_NONE ||
      event->kind == GRACEUI_EVENT_WATCHED || event->kind == GRACEUI_EVENT_UNWATCHED ||
      event->kind == GRACEUI_EVENT_COMMAND || event->kind == GRACEUI_EVENT_TILE) {
    return 0;
  }
  slot = queue_slot(consumer);
  if (slot == NULL) {
    return 0;
  }
  size = event->size < sizeof slot->event ? event->size : (uint32_t)sizeof slot->event;
  memcpy(&slot->event, event, size);
  slot->event.frame = NULL;
  slot->event.frame_capacity = 0;
  slot->event.frame_length = 0;
  slot->event.file = NULL;
  slot->event.file_capacity = 0;
  slot->event.file_length = 0;
  return 1;
}

size_t graceui_mock_call_count(void) {
  return g.call_count;
}

const GraceUiMockCall* graceui_mock_call(size_t index) {
  return index < g.call_count ? &g.chunks[index / MOCK_CALLS_PER_CHUNK][index % MOCK_CALLS_PER_CHUNK].call : NULL;
}

size_t graceui_mock_count(uint32_t slot) {
  size_t count = 0;
  size_t c;
  for (c = 0; c < g.call_count; ++c) {
    count += graceui_mock_call(c)->slot == slot;
  }
  return count;
}

const GraceUiMockCall* graceui_mock_last(uint32_t slot) {
  size_t c = g.call_count;
  while (c > 0) {
    --c;
    if (graceui_mock_call(c)->slot == slot) {
      return graceui_mock_call(c);
    }
  }
  return NULL;
}

const char* graceui_mock_answer_to(uint64_t reply) {
  return reply >= 2 && reply - 2 < g.reply_count && g.replies[reply - 2].answered ? g.replies[reply - 2].frame : NULL;
}

int graceui_mock_file_answer(uint64_t reply, const char** name, const uint8_t** bytes, uint64_t* length) {
  const MockReply* known = reply >= 2 && reply - 2 < g.reply_count ? &g.replies[reply - 2] : NULL;
  const int given = known != NULL && known->file_bytes != NULL;
  if (name != NULL) *name = given ? known->file_name : NULL;
  if (bytes != NULL) *bytes = given ? known->file_bytes : NULL;
  if (length != NULL) *length = given ? known->file_length : 0;
  return given;
}

GraceUiConsumer graceui_mock_input_holder(void) {
  return g.holder;
}

int graceui_mock_menu_page(char* page, size_t capacity) {
  if (!g.menu_open) {
    return 0;
  }
  if (page != NULL && capacity > 0) {
    const size_t length = strlen(g.menu_page);
    const size_t n = length < capacity - 1 ? length : capacity - 1;
    memcpy(page, g.menu_page, n);
    page[n] = '\0';
  }
  return 1;
}

int graceui_mock_input_pointer(uint32_t* wants, uint32_t* shape, float* x, float* y) {
  if (g.holder == 0) {
    return 0;
  }
  if (wants != NULL) {
    *wants = g.holder_wants;
  }
  if (shape != NULL) {
    *shape = g.pointer_shape;
  }
  if (x != NULL) {
    *x = g.pointer_at ? g.pointer_x : -1.0f;
  }
  if (y != NULL) {
    *y = g.pointer_at ? g.pointer_y : -1.0f;
  }
  return 1;
}

/* ---- The desktop (ABI 1.16, G46): what the player does to the mods' windows. */

static MockPanel* window_of(uint64_t panel_id) {
  return panel_id >= 1 && panel_id <= g.panel_count && g.panels[panel_id - 1].owner != 0 &&
                 g.panels[panel_id - 1].window
             ? &g.panels[panel_id - 1]
             : NULL;
}

int graceui_mock_close_window(uint64_t panel_id, uint32_t why) {
  const MockPanel* panel = window_of(panel_id);
  if (panel == NULL || !panel->open) {
    return 0;
  }
  close_window(panel_id, why, 1);
  return 1;
}

int graceui_mock_focus_window(uint64_t panel_id) {
  const MockPanel* panel = window_of(panel_id);
  if (!g.desktop || (panel_id != 0 && (panel == NULL || !panel->open))) {
    return 0;
  }
  focus_window(panel_id);
  return 1;
}

int graceui_mock_resize_window(uint64_t panel_id, float width, float height) {
  MockPanel* panel = window_of(panel_id);
  float w;
  float h;
  if (panel == NULL || !panel->open || (panel->window_flags & GRACEUI_WINDOW_RESIZABLE) == 0 ||
      !(width - width == 0.0f) || !(height - height == 0.0f)) {
    return 0;
  }
  w = width < panel->min_width ? panel->min_width : width > panel->max_width ? panel->max_width : width;
  h = height < panel->min_height ? panel->min_height : height > panel->max_height ? panel->max_height : height;
  if (w == panel->desc.width && h == panel->desc.height) {
    return 0;
  }
  panel->desc.width = w;
  panel->desc.height = h;
  queue_window(panel, panel_id, GRACEUI_WINDOW_RESIZED, 0);
  return 1;
}

void graceui_mock_close_desktop(uint32_t why) {
  ensure_ready();
  close_desktop(why);
}

uint32_t graceui_mock_desktop_open(void) { return g.desktop; }

int graceui_mock_window(uint64_t panel_id, GraceUiMockWindow* out) {
  const MockPanel* panel = window_of(panel_id);
  if (panel == NULL || out == NULL) {
    return 0;
  }
  out->open = panel->open;
  out->focused = g.focus == panel_id ? 1u : 0u;
  out->width = panel->desc.width;
  out->height = panel->desc.height;
  return 1;
}

uint32_t graceui_mock_panel_shown(uint64_t panel_id) {
  return panel_id >= 1 && panel_id <= g.panel_count ? g.panels[panel_id - 1].shown : 0;
}

int graceui_mock_panel_place(uint64_t panel_id, GraceUiPlace* place) {
  if (panel_id == 0 || panel_id > g.panel_count || g.panels[panel_id - 1].owner == 0 || !g.panels[panel_id - 1].placed) {
    return 0;
  }
  if (place != NULL) {
    *place = g.panels[panel_id - 1].place;
  }
  return 1;
}

const char* graceui_mock_panel_list(uint64_t panel_id) {
  return panel_id != 0 && panel_id <= g.panel_count && g.panels[panel_id - 1].owner != 0 ? g.panels[panel_id - 1].list
                                                                                         : NULL;
}

int graceui_mock_panel_bounds(uint64_t panel_id, GraceUiPanelDesc* bounds) {
  if (bounds == NULL || panel_id < 1 || panel_id > g.panel_count || g.panels[panel_id - 1].owner == 0) {
    return 0;
  }
  *bounds = g.panels[panel_id - 1].desc;
  return 1;
}

uint32_t graceui_mock_hotkey_enabled(uint32_t hotkey_id) {
  return hotkey_id >= 1 && hotkey_id <= g.hotkey_count && g.hotkeys[hotkey_id - 1].owner != 0
             ? g.hotkeys[hotkey_id - 1].enabled
             : 0;
}

const char* graceui_mock_hotkey_opens(uint32_t hotkey_id) {
  return hotkey_id >= 1 && hotkey_id <= g.hotkey_count && g.hotkeys[hotkey_id - 1].owner != 0
             ? g.hotkeys[hotkey_id - 1].opens
             : "";
}

uint32_t graceui_mock_present(uint64_t panel_id, const GraceUiPresentFrame* frame, GraceUiDrawList* list) {
  GraceUiPresentFrame standard;
  const MockPanel* panel = panel_id >= 1 && panel_id <= g.panel_count ? &g.panels[panel_id - 1] : NULL;
  uint32_t answer;
  if (panel == NULL || panel->owner == 0 || panel->hook.callback == NULL || list == NULL) {
    return GRACEUI_PRESENT_KEEP;
  }
  if (frame == NULL) {
    memset(&standard, 0, sizeof standard);
    standard.size = sizeof standard;
    standard.frame = 1;
    standard.delta_seconds = 1.0f / 60.0f;
    standard.x = panel->desc.x;
    standard.y = panel->desc.y;
    standard.width = panel->desc.width;
    standard.height = panel->desc.height;
    standard.display_width = 1920;
    standard.display_height = 1080;
    frame = &standard;
  }
  standard = *frame;
  standard.panel = panel_id;
  memset(list, 0, sizeof *list);
  list->size = sizeof *list;
  list->command_size = sizeof(GraceUiDrawCommand);
  g.in_present = 1; /* every slot but has_cap refuses a call from inside it, as GraceUI's do */
  answer = panel->hook.callback(panel->hook.user, &standard, list);
  g.in_present = 0;
  if (answer != GRACEUI_PRESENT_DRAW || !list_in_bounds(list) || list->vertex_count > panel->hook.vertex_capacity ||
      list->index_count > panel->hook.index_capacity || list->command_count > panel->hook.command_capacity) {
    return GRACEUI_PRESENT_KEEP; /* GraceUI draws a list that does not fit, or fails its check, as the submitted one */
  }
  return GRACEUI_PRESENT_DRAW;
}
