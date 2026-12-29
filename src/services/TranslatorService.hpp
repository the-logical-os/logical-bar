#pragma once

#include "core/ConfigManager.hpp"
#include <logical-core/ProcessRunner.hpp>
namespace lbar { using ProcessRunner = lcore::ProcessRunner; }

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace lbar {

class TranslatorService {
public:
  explicit TranslatorService(ProcessRunner &runner);
  ~TranslatorService();

  void init(const BarConfig &cfg);
  void configure(const std::string &src, const std::string &tgt, int delayMs);
  void setInputText(const std::string &text, uint64_t nowMs);
  void setSourceLanguage(const std::string &lang, ConfigManager *cfg = nullptr);
  void setTargetLanguage(const std::string &lang, ConfigManager *cfg = nullptr);

  void tick(uint64_t nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;

  const std::string &sourceLanguage() const { return sourceLang_; }
  const std::string &targetLanguage() const { return targetLang_; }
  const std::string &translatedText() const { return translatedText_; }
  const std::vector<std::string> &languages() const { return languages_; }
  bool busy() const { return busy_; }

  void setSnapshotState(const std::string &src, const std::string &tgt,
                        const std::string &translated,
                        std::vector<std::string> langs = {});

  std::function<void()> onChanged;

private:
  void notify() {
    if (onChanged)
      onChanged();
  }
  void runTranslate();

  ProcessRunner &runner_;
  std::string sourceLang_ = "auto";
  std::string targetLang_ = "auto";
  std::string inputText_;
  std::string translatedText_;
  std::vector<std::string> languages_ = {"auto"};
  int delayMs_ = 300;
  bool pending_ = false;
  uint64_t runAtMs_ = 0;
  bool busy_ = false;
  uint64_t seq_ = 0;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

} // namespace lbar
