// pictures.cpp: the picture route (D370, proposal 0021 §3.4), on the I/O thread. A GET from this PC's own page, under
// a tile's checks (a script's fetch, same origin, the session cookie, on the loopback listener alone: route_network
// refuses a paired device's before it comes here), for a registered space's picture key; its read is the host's
// reader on the server's worker, so that the I/O thread never waits on the disk (§7.6). At most kMaxPictureReads wait
// on the worker at once; past that the page is told to ask again in a second. A picture is sent with no-store, so that
// no browser keeps it on its disk, and with nothing that names the space, the key or the file.
#include <memory>
#include <string>

#include "engine.h"
#include "grace/serve/checks.h"
#include "grace/serve/pictures.h"
#include "grace/serve/response.h"

namespace grace::serve::detail {
namespace {

constexpr std::string_view kNoPicture = "Not found.\n";  // as every other 404 of the server's

}  // namespace

void Engine::picture_get(Connection& c, Clock::time_point now) {
  const RequestHead& head = c.parser.head();
  if (c.network) {
    stat_pictures_refused_.fetch_add(1);
    respond_status(c, 404, kNoPicture, false, now);  // this PC's alone, should a paired device's ever come here
    return;
  }
  const Refusal refusal =
      check_tile_request(head, listener_, kSessionCookie, std::string_view(cookie_.data(), cookie_.size()));
  if (refusal != Refusal::none) {
    stat_pictures_refused_.fetch_add(1);
    refuse(c, refusal, now);
    return;
  }
  PicturePath path;
  bool registered = false;
  if (!head.has_query && parse_picture_path(head.path, path)) {
    std::lock_guard lock(hub_->mutex);
    for (const auto& space : hub_->spaces) {
      if (space->registered.load() && space->description.info.id == path.space) {
        registered = true;
        break;
      }
    }
  }
  if (!registered || !config_.pictures) {
    stat_pictures_none_.fetch_add(1);
    respond_status(c, 404, kNoPicture, false, now);  // nothing is read for a space not here or a key not one
    return;
  }
  if (pictures_reading_ >= kMaxPictureReads) {
    stat_pictures_refused_.fetch_add(1);
    Response response;
    response.status = 503;
    response.retry_after = 1;  // the page asks again in a second
    respond(c, write_response_head(response, c.head), {}, nullptr, now);
    return;
  }
  {
    std::lock_guard lock(worker_mutex_);
    picture_jobs_.push_back(PictureJob{c.serial, std::string(path.space), std::string(path.key)});
  }
  stat_pictures_reading_.store(++pictures_reading_);
  c.phase = Connection::Phase::picture;
  c.deadline = now + config_.timings.write;
  worker_wake_.notify_one();
}

void Engine::take_pictures(Clock::time_point now) {
  std::deque<PictureDone> done;
  {
    std::lock_guard lock(worker_mutex_);
    done.swap(picture_done_);
  }
  for (PictureDone& result : done) {
    if (pictures_reading_ > 0) {
      stat_pictures_reading_.store(--pictures_reading_);
    }
    Connection* c = connection_of(result.serial);
    if (c == nullptr || c->phase != Connection::Phase::picture) {
      continue;  // the GET went away, or timed out, meanwhile: its bytes are let go
    }
    if (result.bytes == nullptr) {
      stat_pictures_none_.fetch_add(1);
      respond_status(*c, 404, kNoPicture, false, now);
      continue;
    }
    stat_pictures_sent_.fetch_add(1);
    Response response;
    response.status = 200;
    response.content_type = "image/jpeg";
    response.content_length = result.bytes->size();
    response.no_store = true;  // no browser keeps the player's pictures on its disk (D370)
    respond(*c, write_response_head(response, c->head), *result.bytes, result.bytes, now);
  }
}

}  // namespace grace::serve::detail
