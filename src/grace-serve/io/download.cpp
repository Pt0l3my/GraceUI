// download.cpp: the file route (D464), on the I/O thread. A space answers a download command with a file: its bytes wait
// here, in memory alone, under a one-use ticket that the command's result names to the session that asked. The page
// fetches them with GET /file on the loopback listener alone, under a tile's checks (a script's fetch, same origin, the
// session cookie) and the ticket, in a field and never in an address; once, within timings.file_ticket. The bytes go as
// application/octet-stream with Content-Disposition: attachment and no-store, and are zeroed when the last holder lets
// go: nothing touches the disk, and no log line names the file.
#include <string>
#include <utility>

#include "../ascii.h"
#include "engine.h"
#include "grace/serve/checks.h"
#include "grace/serve/downloads.h"
#include "grace/serve/response.h"

namespace grace::serve::detail {
namespace {

constexpr std::string_view kNoFile = "Not found.\n";  // as every other 404 of the server's
constexpr std::string_view kBadTicket = "That file is no longer waiting: ask for it again.\n";

}  // namespace

void Engine::give_file(Outgoing& item, Clock::time_point now) {
  Connection* c = connection_of(item.reply.connection);
  if (c == nullptr || c->phase != Connection::Phase::open) {
    return;  // the page that asked has gone, and the file with it
  }
  if (c->network || !item.result) {
    return;  // never a paired device's: its command was refused before its space saw it (§7.2 item 16)
  }
  // One a session: a newer answer's file takes the place of one never fetched. Else a free slot, else the oldest's.
  Download* slot = &downloads_.front();
  for (Download& one : downloads_) {
    if (one.bytes != nullptr && one.session == c->serial) {
      slot = &one;
      break;
    }
    if (slot->bytes != nullptr && (one.bytes == nullptr || one.issued < slot->issued)) {
      slot = &one;
    }
  }
  std::array<char, kTokenChars> token{};
  if (!new_token(token)) {
    send_result_error(*c, *item.port, item.reply.id, protocol::ErrorCode::internal);
    return;
  }
  protocol::GivenFile given;
  given.name = std::move(item.file_name);
  given.bytes = static_cast<std::uint32_t>(item.file->size());
  given.ticket.assign(token.data(), token.size());
  item.result->file = std::move(given);
  *slot = Download{token, c->serial, std::move(item.file), now};
  token.fill(0);
  send_message(*c, protocol::Message{std::move(*item.result)});
}

void Engine::file_get(Connection& c, Clock::time_point now) {
  const RequestHead& head = c.parser.head();
  if (c.network) {
    respond_status(c, 404, kNoFile, false, now);  // this PC's alone, should a paired device's ever come here
    return;
  }
  if (head.has_query || head.method != Method::get) {
    respond_status(c, 404, kNoFile, false, now);
    return;
  }
  const Refusal refusal =
      check_tile_request(head, listener_, kSessionCookie, std::string_view(cookie_.data(), cookie_.size()));
  if (refusal != Refusal::none) {
    refuse(c, refusal, now);
    return;
  }
  std::size_t fields = 0;
  for (const Field& field : head.fields) {
    fields += iequals(field.name, kFileTicketField) ? 1 : 0;
  }
  const std::optional<std::string_view> presented = head.first(kFileTicketField);
  Download* found = nullptr;
  if (fields == 1 && presented && valid_token(*presented)) {
    for (Download& one : downloads_) {
      // Every waiting file's ticket compared in full, as an upload's are.
      if (constant_time_equal(std::string_view(one.token.data(), one.token.size()), *presented) &&
          one.bytes != nullptr && found == nullptr) {
        found = &one;
      }
    }
  }
  if (found == nullptr || now - found->issued >= config_.timings.file_ticket) {
    respond_status(c, 403, kBadTicket, false, now);
    return;
  }
  const std::shared_ptr<const std::string> bytes = std::move(found->bytes);
  *found = Download{};  // used once, whatever follows
  stat_files_given_.fetch_add(1);
  Response response;
  response.status = 200;
  response.content_type = "application/octet-stream";
  response.content_length = bytes->size();
  response.attachment = true;
  respond(c, write_response_head(response, c.head), *bytes, bytes, now);
  c.deadline = now + config_.timings.file;  // longer than a page's own files have: it may be 64 MiB
  log(LogLevel::info, "A file a space gave went to its page.");
}

void Engine::expire_downloads(Clock::time_point now) noexcept {
  for (Download& one : downloads_) {
    if (one.bytes != nullptr && now - one.issued >= config_.timings.file_ticket) {
      one = Download{};
    }
  }
}

void Engine::release_downloads(const Connection& c) noexcept {
  for (Download& one : downloads_) {
    if (one.bytes != nullptr && one.session == c.serial) {
      one = Download{};  // the session that asked is gone: its file with it
    }
  }
}

}  // namespace grace::serve::detail
