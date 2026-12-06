// pictures.h: grace-dev's pictures for the picture route (D370). An author's space folder may hold sample pictures,
// pictures/<key>.jpg, served as GraceUI serves a mod's store; the built-in demo space's are drawn here, of our own
// making, so that its pages show picture faces with no image file in the repository.
#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace grace::dev {

// The demo space's picture for `key`: a dusk harbour and a lamp, its place and warmth from the key's hash, 256 by 192
// pixels as a JPEG. The same key draws the same picture.
std::string demo_picture(std::string_view key);

// An author's sample picture, `folder`/pictures/<key>.jpg, at most 1 MiB: its bytes, or empty.
std::string folder_picture(const std::filesystem::path& folder, std::string_view key);

}  // namespace grace::dev
