// SPDX-License-Identifier: MIT
// tiles.cpp: the tile route on the I/O thread (D298, D299). A GET is checked as an API call (Origin or same-origin
// Fetch Metadata, the cookie), its path parsed and held to its map's bounds; then it is answered from the cache, or asked
// of its space, which answers with SpacePort::answer_tile from any thread. An answer is sent and kept; a request
// unanswered within timings.tile gets "none" for now. Nothing of a tile is logged: the stats count them.
#include <algorithm>
#include <cstring>
#include <string>

#include "engine.h"
#include "grace/serve/checks.h"
#include "grace/serve/response.h"
#include "grace/serve/tiles.h"

namespace grace::serve::detail {
namespace {

constexpr std::size_t kExpiredKept = 64;
constexpr std::string_view kNoTile = "Not found.\n";  // as every other 404 of the server's

std::string cache_key(const TilePath& path) {
  std::string key;
  key.reserve(path.space.size() + path.map.size() + 48);
  key.append(path.space).append("/").append(path.map).append(path.kind == TileKind::image ? "/i/" : "/h/");
  key.append(std::to_string(path.rev)).append("/").append(std::to_string(path.level)).append("/");
  key.append(std::to_string(path.x)).append("/").append(std::to_string(path.y));
  return key;
}

}  // namespace

Refusal Engine::check_device_tile(const Connection& c) const noexcept {
  // As check_device's, with a same-origin GET's missing Origin taken (D299), and never a page load.
  const RequestHead& head = c.parser.head();
  if (head.method != Method::get || is_page_load(head)) {
    return Refusal::cross_site;
  }
  switch (check_origin(head, network_listener_)) {
    case OriginCheck::missing:
      if (!head.sec_fetch_site || *head.sec_fetch_site != "same-origin") {
        return Refusal::origin_missing;
      }
      break;
    case OriginCheck::mismatch:
      return Refusal::origin_mismatch;
    case OriginCheck::ok:
      break;
  }
  if (!fetch_site_allowed(head)) {
    return Refusal::cross_site;
  }
  if (head.cookie && head.cookie->size() > kMaxCookie) {
    return Refusal::cookie_too_large;
  }
  return c.paired ? Refusal::none : Refusal::cookie_missing;
}

void Engine::tile_get(Connection& c, Clock::time_point now) {
  const RequestHead& head = c.parser.head();
  const Refusal refusal = c.network ? check_device_tile(c)
                                    : check_tile_request(head, listener_, kSessionCookie,
                                                         std::string_view(cookie_.data(), cookie_.size()));
  if (refusal != Refusal::none) {
    stat_tiles_refused_.fetch_add(1);
    refuse(c, refusal, now);
    return;
  }
  TilePath path;
  std::shared_ptr<PortState> port;
  if (!head.has_query && parse_tile_path(head.path, path)) {
    std::lock_guard lock(hub_->mutex);
    for (const auto& space : hub_->spaces) {
      if (space->registered.load() && space->description.info.id == path.space) {
        port = space;
        break;
      }
    }
  }
  const MapBounds* map = port != nullptr ? port->description.map(path.map) : nullptr;
  if (map == nullptr || !tile_in_bounds(*map, path.kind, path.level, path.x, path.y) || (c.network && map->pc_only)) {
    stat_tiles_refused_.fetch_add(1);
    respond_status(c, 404, kNoTile, false, now);  // the space is not asked (D299)
    return;
  }
  std::string key = cache_key(path);
  if (const auto hit = tile_index_.find(key); hit != tile_index_.end()) {
    tile_cache_.splice(tile_cache_.begin(), tile_cache_, hit->second);  // the most recently used, first
    stat_tiles_cached_.fetch_add(1);
    respond_tile(c, hit->second->bytes, now);
    return;
  }
  bool full = false;
  {
    std::lock_guard lock(port->mutex);
    // A paired device holds half of a space's waits at most, so that it can never leave this PC's map without tiles.
    const auto devices = std::count_if(port->tile_waits.begin(), port->tile_waits.end(),
                                       [](const PortState::TileWait& w) { return w.device; });
    if (port->tile_waits.size() >= kMaxTileRequests ||
        (c.network && static_cast<std::size_t>(devices) >= kMaxTileRequests / 2)) {
      full = true;
    } else {
      const std::uint32_t id = port->next_tile++;
      if (port->next_tile == 0) {
        port->next_tile = 1;
      }
      port->tile_waits.push_back({c.serial, id, path.kind, key, c.network});
      SpaceEvent event;
      event.kind = SpaceEvent::Kind::tile;
      event.tile = TileKey{std::string(path.map), path.kind, path.rev, path.level, path.x, path.y};
      event.reply = CommandRef{c.serial, id, false};
      port->tiles.push_back(std::move(event));
      c.tile_id = id;
    }
  }
  if (full) {
    stat_tiles_refused_.fetch_add(1);
    Response response;
    response.status = 503;
    response.retry_after = 1;  // the view asks again in a second (D299)
    respond(c, write_response_head(response, c.head), {}, nullptr, now);
    return;
  }
  stat_tiles_asked_.fetch_add(1);
  c.tile_port = port;
  c.phase = Connection::Phase::tile;
  c.deadline = now + config_.timings.tile;
  if (port->wake) {
    port->wake();  // on the I/O thread, as for a command: the host wakes the space's thread
  }
}

void Engine::respond_tile(Connection& c, const std::shared_ptr<const std::string>& bytes,
                          Clock::time_point now) noexcept {
  c.tile_port.reset();
  Response response;
  if (bytes == nullptr) {
    stat_tiles_none_.fetch_add(1);
    response.status = 204;
    respond(c, write_response_head(response, c.head), {}, nullptr, now);
    return;
  }
  stat_tiles_sent_.fetch_add(1);
  response.status = 200;
  response.content_type = "application/octet-stream";
  response.content_length = bytes->size();
  response.no_store = true;  // no browser keeps the player's map on its disk (D299)
  respond(c, write_response_head(response, c.head), *bytes, bytes, now);
}

void Engine::tile_answer(Outgoing& item, Clock::time_point now) {
  // Kept first, whether or not its view still waits: bytes or none (a stale answer is not kept).
  if (item.tile_status != TileStatus::stale && !item.tile_key.empty() &&
      tile_index_.find(item.tile_key) == tile_index_.end()) {
    std::string map;
    // The key is "<space>/<map>/<kind>/...": the map's id is its second part.
    const std::size_t first = item.tile_key.find('/');
    const std::size_t second = first == std::string::npos ? first : item.tile_key.find('/', first + 1);
    if (second != std::string::npos) {
      map = item.tile_key.substr(first + 1, second - first - 1);
    }
    const std::size_t size = item.frame != nullptr ? item.frame->size() : 0;
    tile_cache_.push_front(CachedTile{item.tile_key, item.port, std::move(map), item.frame});
    tile_index_[item.tile_key] = tile_cache_.begin();
    tile_bytes_ += size;
    // Its bytes and its entries both bounded: a none holds no bytes, but its entry is counted (D320).
    while ((tile_bytes_ > kTileCacheBytes || tile_cache_.size() > config_.tile_cache_entries) && !tile_cache_.empty()) {
      const CachedTile& oldest = tile_cache_.back();
      tile_bytes_ -= oldest.bytes != nullptr ? oldest.bytes->size() : 0;
      tile_index_.erase(oldest.key);
      tile_cache_.pop_back();
    }
    stat_tile_bytes_.store(tile_bytes_);
    stat_tile_entries_.store(tile_cache_.size());
  }
  for (const auto& slot : pool_) {
    Connection& c = *slot;
    if (c.phase == Connection::Phase::tile && c.serial == item.reply.connection && c.tile_id == item.reply.id &&
        c.tile_port == item.port) {
      if (item.tile_status == TileStatus::stale) {
        c.tile_port.reset();
        stat_tiles_refused_.fetch_add(1);
        respond_status(c, 404, kNoTile, false, now);  // the view reads the new revision, then asks again
      } else {
        respond_tile(c, item.frame, now);
      }
      return;
    }
  }
}

void Engine::forget_tile(Connection& c) noexcept {
  if (c.tile_port == nullptr) {
    return;
  }
  try {
    std::lock_guard lock(c.tile_port->mutex);
    auto& waits = c.tile_port->tile_waits;
    const auto it = std::find_if(waits.begin(), waits.end(), [&](const PortState::TileWait& w) {
      return w.connection == c.serial && w.id == c.tile_id;
    });
    if (it != waits.end()) {
      waits.erase(it);
      auto& expired = c.tile_port->tile_expired;
      expired.push_back((c.serial << 32) | c.tile_id);  // a late answer is told it came too late
      if (expired.size() > kExpiredKept) {
        expired.pop_front();
      }
      // Not yet polled: the space never hears of it.
      auto& asked = c.tile_port->tiles;
      std::erase_if(asked, [&](const SpaceEvent& e) {
        return e.reply.connection == c.serial && e.reply.id == c.tile_id;
      });
    }
  } catch (...) {
  }
  c.tile_port.reset();
}

void Engine::tile_timeout(Connection& c, Clock::time_point now) noexcept {
  forget_tile(c);
  respond_tile(c, nullptr, now);  // none for now (D298): the view may ask again
}

void Engine::tile_revision(const std::shared_ptr<PortState>& held_port, std::size_t topic, std::uint64_t rev) noexcept {
  PortState& port = *held_port;
  if (topic >= port.declared) {
    return;
  }
  const std::string& id = port.description.topics[topic].id;
  for (const MapBounds& map : port.description.maps) {
    if (map.revision != id) {
      continue;
    }
    bool changed = true;
    bool seen = false;
    for (MapRevision& r : map_revisions_) {
      const auto held = r.port.lock();
      if (held.get() == &port && r.topic == topic) {
        seen = true;
        changed = r.rev != rev;
        r.rev = rev;
      }
    }
    if (!seen) {
      std::erase_if(map_revisions_, [](const MapRevision& r) { return r.port.expired(); });
      try {
        map_revisions_.push_back({held_port, topic, rev});
      } catch (...) {
      }
    }
    if (changed) {
      // A new revision: what the old one showed may no longer be shown (D90), so the map's tiles go (D299).
      for (auto it = tile_cache_.begin(); it != tile_cache_.end();) {
        if (it->port.get() == &port && it->map == map.id) {
          tile_bytes_ -= it->bytes != nullptr ? it->bytes->size() : 0;
          tile_index_.erase(it->key);
          it = tile_cache_.erase(it);
        } else {
          ++it;
        }
      }
      stat_tile_bytes_.store(tile_bytes_);
      stat_tile_entries_.store(tile_cache_.size());
    }
  }
}

void Engine::drop_removed_tiles() noexcept {
  for (auto it = tile_cache_.begin(); it != tile_cache_.end();) {
    if (!it->port->registered.load()) {
      tile_bytes_ -= it->bytes != nullptr ? it->bytes->size() : 0;
      tile_index_.erase(it->key);
      it = tile_cache_.erase(it);
    } else {
      ++it;
    }
  }
  std::erase_if(map_revisions_, [](const MapRevision& r) {
    const auto held = r.port.lock();
    return held == nullptr || !held->registered.load();
  });
  stat_tile_bytes_.store(tile_bytes_);
  stat_tile_entries_.store(tile_cache_.size());
}

}  // namespace grace::serve::detail
