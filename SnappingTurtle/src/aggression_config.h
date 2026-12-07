#pragma once

#include <algorithm>
#include <array>
#include <charconv>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace aggression_config {

struct Settings {
  int minimum_style_score = -1;
  int minimum_winning_eval_cp = 150;
  int neutral_eval_band_cp = 20;
  int neutral_max_score_drop_cp = 20;
  int named_gambit_max_eval_cp = 100;
  int maximum_score_window_cp = 5000;
  int minimum_retained_eval_cp = 200;
  int risk_drop_start_eval_cp = 100;
  int risk_drop_percent = 35;
  int cp_loss_score_window_per_cp = 2;
  int cp_loss_score_window_max_cp = 150;
  int tactical_gain_threshold_cp = 500;
  int tactical_gain_slack_cp = 200;
  int named_gambit_style_bonus = 10000;
  int minimum_king_pressure = 5;
  int check_style_weight = 100;
  int king_pressure_style_weight = 10;
  int unsound_sacrifice_style_bonus = 1000;
  int material_sacrifice_style_bonus = 250;
  int material_sacrifice_weight_percent = 50;
  int maximum_material_sacrifice_style_cp = 500;
  int aggressive_style_search_max_ms = 500;
  int aggressive_style_search_time_divisor = 5;
  int aggressive_style_search_extra_ms = 0;
  int torment_style_search_max_ms = 1200;
  int torment_style_search_extra_ms = 300;
};

struct SettingEntry {
  std::string_view name;
  int Settings::*member;
  int minimum;
  int maximum;
};

inline constexpr std::array<SettingEntry, 26> setting_entries{{
    {"minimum_style_score", &Settings::minimum_style_score, -1, 100000},
    {"minimum_winning_eval_cp", &Settings::minimum_winning_eval_cp, 0, 20000},
    {"neutral_eval_band_cp", &Settings::neutral_eval_band_cp, 0, 2000},
    {"neutral_max_score_drop_cp", &Settings::neutral_max_score_drop_cp, 0,
     2000},
    {"named_gambit_max_eval_cp", &Settings::named_gambit_max_eval_cp, 0, 5000},
    {"maximum_score_window_cp", &Settings::maximum_score_window_cp, 0, 20000},
    {"minimum_retained_eval_cp", &Settings::minimum_retained_eval_cp, 0,
     20000},
    {"risk_drop_start_eval_cp", &Settings::risk_drop_start_eval_cp, 0, 20000},
    {"risk_drop_percent", &Settings::risk_drop_percent, 0, 100},
    {"cp_loss_score_window_per_cp",
     &Settings::cp_loss_score_window_per_cp, 0, 1000},
    {"cp_loss_score_window_max_cp",
     &Settings::cp_loss_score_window_max_cp, 0, 20000},
    {"tactical_gain_threshold_cp", &Settings::tactical_gain_threshold_cp, 0,
     20000},
    {"tactical_gain_slack_cp", &Settings::tactical_gain_slack_cp, 0, 20000},
    {"named_gambit_style_bonus", &Settings::named_gambit_style_bonus, 0,
     100000},
    {"minimum_king_pressure", &Settings::minimum_king_pressure, 0, 10000},
    {"check_style_weight", &Settings::check_style_weight, 0, 100000},
    {"king_pressure_style_weight", &Settings::king_pressure_style_weight, 0,
     100000},
    {"unsound_sacrifice_style_bonus", &Settings::unsound_sacrifice_style_bonus,
     0, 100000},
    {"material_sacrifice_style_bonus",
     &Settings::material_sacrifice_style_bonus, 0, 100000},
    {"material_sacrifice_weight_percent",
     &Settings::material_sacrifice_weight_percent, 0, 1000},
    {"maximum_material_sacrifice_style_cp",
     &Settings::maximum_material_sacrifice_style_cp, 0, 20000},
    {"aggressive_style_search_max_ms",
     &Settings::aggressive_style_search_max_ms, 0, 120000},
    {"aggressive_style_search_time_divisor",
     &Settings::aggressive_style_search_time_divisor, 1, 1000},
    {"aggressive_style_search_extra_ms",
     &Settings::aggressive_style_search_extra_ms, 0, 120000},
    {"torment_style_search_max_ms", &Settings::torment_style_search_max_ms, 0,
     120000},
    {"torment_style_search_extra_ms",
     &Settings::torment_style_search_extra_ms, 0, 120000},
}};

inline std::filesystem::path configuration_path = "aggression.ini";

inline Settings &current() {
  static thread_local Settings settings;
  return settings;
}

inline std::string trim(std::string value) {
  auto is_space = [](unsigned char character) {
    return std::isspace(character) != 0;
  };
  auto first = std::find_if_not(value.begin(), value.end(), is_space);
  auto last = std::find_if_not(value.rbegin(), value.rend(), is_space).base();
  return first < last ? std::string(first, last) : std::string{};
}

inline void set_executable_path(const char *executable_path) {
  if (!executable_path || !*executable_path) {
    return;
  }
  std::error_code error;
  std::filesystem::path absolute_path =
      std::filesystem::absolute(executable_path, error);
  if (error) {
    std::cerr << "Could not resolve engine path for aggression.ini: "
              << error.message() << '\n';
    return;
  }
  configuration_path = absolute_path.parent_path() / "aggression.ini";
}

inline void set_configuration_path(std::filesystem::path path) {
  configuration_path = std::move(path);
}

inline void reload() {
  Settings updated;
  std::ifstream input(configuration_path);
  if (!input) {
    std::error_code error;
    bool exists = std::filesystem::exists(configuration_path, error);
    if (exists || error) {
      std::cerr << "Could not read aggression settings at "
                << configuration_path.string();
      if (error) {
        std::cerr << ": " << error.message();
      }
      std::cerr << "; using built-in defaults.\n";
    }
    current() = updated;
    return;
  }

  std::string line;
  size_t line_number = 0;
  while (std::getline(input, line)) {
    line_number++;
    std::string entry = trim(line);
    if (entry.empty() || entry.front() == '#' || entry.front() == ';') {
      continue;
    }
    size_t equals = entry.find('=');
    if (equals == std::string::npos) {
      std::cerr << "Ignoring malformed aggression.ini line " << line_number
                << ".\n";
      continue;
    }

    std::string key = trim(entry.substr(0, equals));
    std::string value = trim(entry.substr(equals + 1));
    size_t comment = value.find_first_of("#;");
    if (comment != std::string::npos) {
      value = trim(value.substr(0, comment));
    }

    auto setting = std::find_if(
        setting_entries.begin(), setting_entries.end(),
        [&key](const SettingEntry &candidate) {
          return candidate.name == key;
        });
    if (setting == setting_entries.end()) {
      std::cerr << "Unknown aggression.ini setting '" << key << "' on line "
                << line_number << ".\n";
      continue;
    }

    int parsed_value = 0;
    auto result = std::from_chars(value.data(), value.data() + value.size(),
                                  parsed_value);
    if (result.ec != std::errc{} || result.ptr != value.data() + value.size() ||
        parsed_value < setting->minimum ||
        parsed_value > setting->maximum) {
      std::cerr << "Invalid value for aggression.ini setting '" << key
                << "' on line " << line_number << ".\n";
      continue;
    }
    updated.*(setting->member) = parsed_value;
  }

  if (input.bad()) {
    std::cerr << "Error while reading aggression.ini; using built-in defaults.\n";
    updated = Settings{};
  }
  current() = updated;
}

} // namespace aggression_config
