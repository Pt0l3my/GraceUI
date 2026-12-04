// SPDX-License-Identifier: MIT
// parts.cpp: a row drawer's member (parts.h).
#include "grace/view/parts.h"

namespace grace::view {
namespace {

using protocol::Json;

constexpr const char* kFaultContent = "a part has one of fields, text or runs";
constexpr const char* kFaultFolded = "folded is true or false";
constexpr const char* kFaultFields =
    "fields are 1 to 16, each a label of 1 to 64 characters and a value of at most 1024";
constexpr const char* kFaultText = "a text is words, at most 64 KiB";
constexpr const char* kFaultRuns = "runs are 1 to 512, each a text, at most 64 KiB in all";
constexpr const char* kFaultMark = "a run's mark is muted or struck, with a note of 1 to 64 characters";

// Characters as code points: UTF-8's bytes that start one.
std::size_t chars(const std::string& text) {
  std::size_t n = 0;
  for (const char c : text) {
    n += (static_cast<unsigned char>(c) & 0xC0) != 0x80 ? 1 : 0;
  }
  return n;
}

bool words(const Json& v, std::size_t min, std::size_t max) {
  if (!v.is_string()) {
    return false;
  }
  const std::size_t n = chars(v.get_ref<const std::string&>());
  return n >= min && n <= max;
}

// A part's fields, text or runs into `part`, or the rule they break.
const char* content(const Json& in, DrawerPart& part) {
  const int kinds = (in.contains("fields") ? 1 : 0) + (in.contains("text") ? 1 : 0) + (in.contains("runs") ? 1 : 0);
  if (kinds != 1) {
    return kFaultContent;
  }
  if (in.contains("fields")) {
    const Json& fields = in["fields"];
    if (!fields.is_array() || fields.empty() || fields.size() > kPartFieldsMax) {
      return kFaultFields;
    }
    for (const Json& f : fields) {
      if (!f.is_object() || !f.contains("label") || !words(f["label"], 1, kPartLabelMax) || !f.contains("value") ||
          !words(f["value"], 0, kPartValueMax)) {
        return kFaultFields;
      }
      part.fields.push_back({f["label"].get<std::string>(), f["value"].get<std::string>()});
    }
    part.kind = DrawerPart::Kind::fields;
    return nullptr;
  }
  if (in.contains("text")) {
    if (!in["text"].is_string() || in["text"].get_ref<const std::string&>().size() > kPartTextMax) {
      return kFaultText;
    }
    if (!in["text"].get_ref<const std::string&>().empty()) {
      part.runs.push_back({in["text"].get<std::string>(), PartRun::Mark::none, {}});
    }
    part.kind = DrawerPart::Kind::text;
    return nullptr;
  }
  const Json& runs = in["runs"];
  if (!runs.is_array() || runs.empty() || runs.size() > kPartRunsMax) {
    return kFaultRuns;
  }
  std::size_t total = 0;
  for (const Json& r : runs) {
    if (!r.is_object() || !r.contains("text") || !r["text"].is_string()) {
      return kFaultRuns;
    }
    PartRun run{r["text"].get<std::string>(), PartRun::Mark::none, {}};
    total += run.text.size();
    if (r.contains("mark") || r.contains("note")) {
      const std::string mark = r.contains("mark") && r["mark"].is_string() ? r["mark"].get<std::string>() : "";
      if ((mark != "muted" && mark != "struck") || !r.contains("note") || !words(r["note"], 1, kPartLabelMax)) {
        return kFaultMark;
      }
      run.mark = mark == "muted" ? PartRun::Mark::muted : PartRun::Mark::struck;
      run.note = r["note"].get<std::string>();
    }
    if (!run.text.empty()) {
      part.runs.push_back(std::move(run));
    }
  }
  if (total > kPartTextMax) {
    part.runs.clear();
    return kFaultRuns;
  }
  part.kind = DrawerPart::Kind::text;
  return nullptr;
}

const char* mark_name(PartRun::Mark mark) {
  switch (mark) {
    case PartRun::Mark::muted: return "muted";
    case PartRun::Mark::struck: return "struck";
    case PartRun::Mark::none: break;
  }
  return "none";
}

}  // namespace

DrawerMember parse_member(const Json& body) {
  DrawerMember out;
  if (!body.is_object()) {
    return out;
  }
  if (body.contains("gone")) {
    if (words(body["gone"], 1, kPartGoneMax)) {
      out.state = DrawerMember::State::gone;
      out.gone = body["gone"].get<std::string>();
    }
    return out;
  }
  if (!body.contains("parts") || !body["parts"].is_array()) {
    return out;
  }
  out.state = DrawerMember::State::parts;
  for (const Json& in : body["parts"]) {
    if (out.parts.size() == kPartsMax) {
      break;
    }
    if (!in.is_object() || !in.contains("label") || !words(in["label"], 1, kPartLabelMax)) {
      continue;  // no label to show it under
    }
    DrawerPart part;
    part.label = in["label"].get<std::string>();
    const char* fault = nullptr;
    if (in.contains("folded") && !in["folded"].is_boolean()) {
      fault = kFaultFolded;
    } else {
      part.folded = in.contains("folded") && in["folded"].get<bool>();
      fault = content(in, part);
    }
    if (fault != nullptr) {
      part.kind = DrawerPart::Kind::invalid;
      part.fields.clear();
      part.runs.clear();
      part.fault = fault;
    }
    out.parts.push_back(std::move(part));
  }
  return out;
}

Json member_json(const DrawerMember& member) {
  if (member.state == DrawerMember::State::invalid) {
    return Json::object({{"state", "invalid"}});
  }
  if (member.state == DrawerMember::State::gone) {
    return Json::object({{"state", "gone"}, {"gone", member.gone}});
  }
  Json parts = Json::array();
  for (const DrawerPart& p : member.parts) {
    Json part = Json::object({{"label", p.label}, {"folded", p.folded}});
    switch (p.kind) {
      case DrawerPart::Kind::fields: {
        part["kind"] = "fields";
        Json fields = Json::array();
        for (const PartField& f : p.fields) {
          fields.push_back(Json::object({{"label", f.label}, {"value", f.value}}));
        }
        part["fields"] = std::move(fields);
        break;
      }
      case DrawerPart::Kind::text: {
        part["kind"] = "text";
        Json runs = Json::array();
        for (const PartRun& r : p.runs) {
          Json run = Json::object({{"text", r.text}, {"mark", mark_name(r.mark)}});
          if (r.mark != PartRun::Mark::none) {
            run["note"] = r.note;
          }
          runs.push_back(std::move(run));
        }
        part["runs"] = std::move(runs);
        break;
      }
      case DrawerPart::Kind::invalid:
        part["kind"] = "invalid";
        part["fault"] = p.fault;
        break;
    }
    parts.push_back(std::move(part));
  }
  return Json::object({{"state", "parts"}, {"parts", std::move(parts)}});
}

std::string part_text(const DrawerPart& part) {
  std::string out;
  for (const PartRun& r : part.runs) {
    out += r.text;
  }
  return out;
}

}  // namespace grace::view
