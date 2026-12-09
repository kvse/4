// scripts/game_check.py: the game files the tool accepts (Dark Souls III with update 01.03 merged in, one exact eboot).
#pragma once
#include <optional>
#include <string>

struct Problem {
    std::string kind, title, version;
    std::string game;  // ds3 fork: the matched profile's name ("" when no supported title matched)
};
// None for the supported game (or with BB_SKIP_GAME_CHECK=1); image_hash is the SHA-256 of eboot.bin's
// loaded image.
std::optional<Problem> game_problem(const std::string& game, const std::string& image_hash);
std::string game_explain(const Problem& p);
bool game_check_skipped();
// True for the TITLE_IDs of the supported Dark Souls III releases; the PKG step of bb-recomp checks them before unpacking.
bool is_supported_title(const std::string& title_id);
// The supported game a TITLE_ID belongs to ("Dark Souls III"), or "" for none.
std::string supported_game_name(const std::string& title_id);
// The APP_VER the AOT library is built from ("01.03") and a TITLE_ID to show in examples ("CUSA07439").
const char* supported_version();
const char* supported_title_example();
