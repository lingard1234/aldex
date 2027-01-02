#include "aldex/plc/Interlocks.hpp"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace aldex::plc {
namespace {

// Names used in interlocks.yaml, in enum order.
constexpr std::array<std::string_view, kOutputCount> kOutputNames{
    "LLA.Door", "LLA.Gate",   "LLB.Door",   "LLB.Gate",  "PM1.Gate", "PM2.Gate",
    "PM3.Gate", "PM1.ALD1",   "PM1.ALD2",   "PM2.ALD1",  "PM2.ALD2", "PM3.ALD1",
    "PM3.ALD2", "PM1.Heater", "PM2.Heater", "PM3.Heater"};
constexpr std::array<std::string_view, kAnalogCount> kAnalogNames{
    "LLA.Pressure", "LLB.Pressure",   "TM.Pressure",    "PM1.Pressure",  "PM2.Pressure",
    "PM3.Pressure", "PM1.HeaterTemp", "PM2.HeaterTemp", "PM3.HeaterTemp"};
constexpr std::array<std::string_view, kDigitalCount> kDigitalNames{"PM1.HeaterOk", "PM2.HeaterOk",
                                                                    "PM3.HeaterOk"};

template <typename Id, std::size_t N>
Id lookUp(const std::array<std::string_view, N>& names, const std::string& name) {
  const auto it = std::ranges::find(names, name);
  if (it == names.end()) throw std::runtime_error("unknown name " + name);
  return static_cast<Id>(it - names.begin());
}

bool isHeater(Output o) { return at(o) >= at(Output::Pm1Heater); }

std::string hex(std::uint32_t value) {
  std::ostringstream out;
  out << "0x" << std::hex << std::uppercase << std::setw(8) << std::setfill('0') << value;
  return out.str();
}

// {name: value} with exactly one entry.
std::pair<Analog, std::string> comparison(const YAML::Node& node) {
  if (!node.IsMap() || node.size() != 1) throw std::runtime_error("expected one comparison");
  const auto entry = *node.begin();
  return {lookUp<Analog>(kAnalogNames, entry.first.as<std::string>()),
          entry.second.as<std::string>()};
}

InterlockRule parseRule(const YAML::Node& node) {
  if (!node.IsMap()) throw std::runtime_error("expected a map");
  // A misspelled condition must not be dropped in silence.
  for (const auto& entry : node) {
    const auto key = entry.first.as<std::string>();
    constexpr std::array<std::string_view, 6> kKeys{"id",    "output",    "closed",
                                                    "below", "not_above", "ok"};
    if (std::ranges::find(kKeys, key) == kKeys.end())
      throw std::runtime_error("unknown key " + key);
  }
  if (!node["id"] || !node["output"]) throw std::runtime_error("id and output are required");

  InterlockRule rule;
  rule.id = node["id"].as<int>();
  if (rule.id < 1 || rule.id > std::numeric_limits<std::int16_t>::max()) {
    throw std::runtime_error("id must be 1 to 32767");  // it goes into an INT16 register
  }
  rule.output = lookUp<Output>(kOutputNames, node["output"].as<std::string>());
  if (const YAML::Node closed = node["closed"]) {
    if (!closed.IsSequence() || closed.size() == 0) {
      throw std::runtime_error("closed must be a list");
    }
    for (const YAML::Node& name : closed) {
      const auto other = lookUp<Output>(kOutputNames, name.as<std::string>());
      if (other == rule.output) throw std::runtime_error("an output cannot depend on itself");
      if (isHeater(other)) throw std::runtime_error("a heater has no closed switch");
      rule.closed.push_back(other);
    }
  }
  if (const YAML::Node below = node["below"]) {
    const auto [value, text] = comparison(below);
    const auto limit = YAML::Node(text).as<double>();
    if (!std::isfinite(limit)) throw std::runtime_error("below needs a finite number");
    rule.below = {value, limit};
  }
  if (const YAML::Node notAbove = node["not_above"]) {
    const auto [value, text] = comparison(notAbove);
    rule.notAbove = {value, lookUp<Analog>(kAnalogNames, text)};
  }
  if (const YAML::Node ok = node["ok"]) {
    rule.ok = lookUp<Digital>(kDigitalNames, ok.as<std::string>());
  }
  if (rule.closed.empty() && !rule.below && !rule.notAbove && !rule.ok) {
    throw std::runtime_error("no condition");
  }
  return rule;
}

InterlockTable failed(std::string error) {
  InterlockTable table;
  table.errors.push_back(std::move(error));
  return table;
}

}  // namespace

std::uint32_t crc32(std::string_view text) noexcept {
  std::uint32_t crc = 0xFFFFFFFFU;
  for (const char c : text) {
    crc ^= static_cast<std::uint8_t>(c);
    for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1U) ^ ((crc & 1U) != 0 ? 0xEDB88320U : 0U);
  }
  return ~crc;
}

InterlockTable parseInterlocks(std::string_view raw) {
  std::string text(raw);
  std::erase(text, '\r');
  const std::size_t firstLine = text.find('\n');
  if (!text.starts_with("crc32:") || firstLine == std::string::npos) {
    return failed("the first line must be crc32");
  }
  InterlockTable table;
  try {
    const std::uint32_t actual = crc32(std::string_view(text).substr(firstLine + 1));
    const YAML::Node root = YAML::Load(text);
    if (root["crc32"].as<std::uint32_t>() != actual) {
      return failed("crc32 does not match, the table was changed. The rules give " + hex(actual));
    }
    const YAML::Node rules = root["rules"];
    if (!rules || !rules.IsSequence()) return failed("rules must be a list");
    for (std::size_t i = 0; i < rules.size(); ++i) {
      try {
        table.rules.push_back(parseRule(rules[i]));
      } catch (const std::exception& e) {
        table.errors.push_back("rule " + std::to_string(i + 1) + ": " + e.what());
      }
    }
  } catch (const std::exception& e) {
    return failed(e.what());
  }
  for (std::size_t o = 0; o < kOutputCount; ++o) {
    if (std::ranges::none_of(table.rules, [&](const auto& r) { return at(r.output) == o; })) {
      table.errors.push_back("no rule for " + std::string(kOutputNames.at(o)));
    }
  }
  return table;
}

InterlockTable loadInterlocks(const std::filesystem::path& file) {
  std::ifstream in(file, std::ios::binary);
  const std::string text(std::istreambuf_iterator<char>(in), {});
  InterlockTable table = in ? parseInterlocks(text) : failed("cannot read the file");
  for (std::string& error : table.errors) error.insert(0, file.string() + ": ");
  return table;
}

Interlocks::Interlocks(InterlockTable table) {
  if (table.ok()) rules_ = std::move(table.rules);
  for (const InterlockRule& rule : rules_) covered_[at(rule.output)] = true;
}

bool Interlocks::holds(const InterlockRule& rule, const InterlockInputs& in,
                       const OutputBits& requested) const noexcept {
  const bool wasOn = on_[at(rule.output)];
  for (const Output other : rule.closed) {
    const std::size_t o = at(other);
    if (!in.closed[o] || on_[o]) return false;
    // Two new requests in one scan block each other, so the order of the table does not matter.
    // A new request does not shut something that is already open.
    if (requested[o] && !wasOn) return false;
  }
  if (rule.ok && !in.ok[at(*rule.ok)]) return false;
  // Written so that NaN fails.
  if (rule.below && !(in.analog[at(rule.below->value)] < rule.below->limit)) return false;
  return !rule.notAbove ||
         in.analog[at(rule.notAbove->value)] <= in.analog[at(rule.notAbove->limit)];
}

const OutputBits& Interlocks::apply(const InterlockInputs& in,
                                    const OutputBits& requested) noexcept {
  for (std::size_t o = 0; o < kOutputCount; ++o) {
    blockedBy_[o] = requested[o] && !covered_[o] ? kNoTable : 0;
  }
  // Every rule is judged against the last scan first, and on_ changes only afterwards.
  const auto block = [&](const InterlockRule& rule) {
    int& id = blockedBy_[at(rule.output)];
    if (requested[at(rule.output)] && id == 0) id = rule.id;
  };
  for (const InterlockRule& rule : rules_) {
    if (!holds(rule, in, requested)) block(rule);
  }
  for (std::size_t o = 0; o < kOutputCount; ++o) on_[o] = requested[o] && blockedBy_[o] == 0;

  // A pair with a rule on one side only is not settled above: the guarded output has to go.
  for (const InterlockRule& rule : rules_) {
    if (!on_[at(rule.output)]) continue;
    if (std::ranges::any_of(rule.closed, [&](Output other) { return on_[at(other)]; })) {
      block(rule);
      on_[at(rule.output)] = false;
    }
  }
  return on_;
}

}  // namespace aldex::plc
