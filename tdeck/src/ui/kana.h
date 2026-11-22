#pragma once
#include <string>

namespace ui {

// Composer interface for text input (kana). CORE's TextField uses ui::Composer*.
class Composer {
public:
  virtual ~Composer() = default;
  // Returns true if the char was consumed into preedit/commit handling.
  virtual bool feed(char c, std::string& commit, std::string& preedit) = 0;
  // Returns true if it consumed a key from preedit (false => caller deletes committed text).
  virtual bool backspace(std::string& preedit) = 0;
  // Flush remaining preedit into commit.
  virtual void flush(std::string& commit) = 0;
  virtual void reset() = 0;
};

// Romaji -> hiragana composer.
class RomajiKana : public Composer {
public:
  RomajiKana();
  bool feed(char c, std::string& commit, std::string& preedit) override;
  bool backspace(std::string& preedit) override;
  void flush(std::string& commit) override;
  void reset() override;
private:
  std::string pending_;
  // Convert pending_ as far as possible; append committed kana to `out`.
  // If end==true, convert trailing leftovers (e.g. lone "n" -> "n").
  void convert(std::string& out, bool end);
};

// Convert hiragana UTF-8 to katakana UTF-8.
std::string toKatakana(const std::string& utf8);

} // namespace ui