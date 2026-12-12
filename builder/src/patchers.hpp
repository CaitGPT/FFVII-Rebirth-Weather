// Weather Foliage builder: the shader patches (ports of bend.py, build E, and ground_wet.py, build F).
#pragma once
#include "irtext.hpp"

#include <utility>

// Returns (patched text, info for the log). Throws PatchError when a pattern does not match.
std::pair<std::string, std::string> bend_patch(const std::string& text);
// Throws NotGround for the debug colour permutations (left vanilla, not a failure).
std::pair<std::string, std::string> ground_wet_patch(const std::string& text);
// Every View word either helper writes (ground_wet.written_words()).
std::vector<int> written_words();
