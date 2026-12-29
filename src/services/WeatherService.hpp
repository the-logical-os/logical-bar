#pragma once

#include <logical-core/ProcessRunner.hpp>
namespace lbar { using ProcessRunner = lcore::ProcessRunner; }

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace lbar {

struct WeatherData {
  std::string temp = "--°";
  std::string tempFeelsLike = "--°";
  std::string city = "";
  std::string wCode = "119";
  std::string uv = "0";
  std::string humidity = "0%";
  std::string windDir = "N";
  std::string wind = "0 km/h";
  std::string precip = "0 mm";
  std::string visib = "0 km";
  std::string press = "0 hPa";
  std::string sunrise = "00:00";
  std::string sunset = "00:00";
  std::string lastRefresh = "";
  bool valid = false;
};

class WeatherService {
public:
  explicit WeatherService(ProcessRunner &runner);
  ~WeatherService();

  void configure(bool enabled, bool useGps, const std::string &city,
                 bool useUscs, int fetchIntervalMin);
  void refresh();
  void tick(uint64_t nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;

  const WeatherData &data() const { return data_; }
  void setSnapshotData(const WeatherData &d) { data_ = d; }

  std::function<void()> onChanged;

private:
  void parseJson(const std::string &raw);

  ProcessRunner &runner_;
  WeatherData data_{};
  bool enabled_ = false;
  bool useGps_ = false;
  std::string city_;
  bool useUscs_ = false;
  int intervalMs_ = 10 * 60 * 1000;
  uint64_t nextFetchMs_ = 0;
  bool fetching_ = false;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

} // namespace lbar
