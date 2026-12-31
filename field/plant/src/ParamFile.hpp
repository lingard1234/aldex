#pragma once
// Reading parameter files without defaults: every error is a std::runtime_error naming the key.

#include <yaml-cpp/yaml.h>

#include <cmath>
#include <stdexcept>
#include <string>

namespace aldex::plant {

inline void require(bool ok, const std::string& name, const std::string& rule) {
  if (!ok) throw std::runtime_error(name + " must be " + rule);
}

inline YAML::Node child(const YAML::Node& parent, const std::string& key, const std::string& name) {
  if (!parent.IsMap() || !parent[key]) throw std::runtime_error(name + " is missing");
  return parent[key];
}

template <typename T>
T read(const YAML::Node& section, const std::string& key, const std::string& name) {
  const YAML::Node value = child(section, key, name);
  try {
    return value.as<T>();
  } catch (const YAML::Exception&) {
    throw std::runtime_error(name + " has an invalid value");
  }
}

inline double readNumber(const YAML::Node& section, const std::string& key,
                         const std::string& name) {
  const auto value = read<double>(section, key, name);
  require(std::isfinite(value), name, "a finite number");
  return value;
}

}  // namespace aldex::plant
