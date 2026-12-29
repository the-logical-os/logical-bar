#pragma once

#include <logical-core/ProcessRunner.hpp>
namespace lbar { using ProcessRunner = lcore::ProcessRunner; }

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace lbar {

struct AudioDeviceInfo {
  int id = -1;
  std::string name;
  double volume = 0.0;
  bool muted = false;
  bool isDefault = false;
  bool isStream = false;
};

struct AudioState {
  bool ready = false;
  double sinkVolume = 0.5;
  bool sinkMuted = false;
  double sourceVolume = 0.5;
  bool sourceMuted = false;
  std::vector<AudioDeviceInfo> sinks;
  std::vector<AudioDeviceInfo> sources;
  std::vector<AudioDeviceInfo> sinkStreams;
  std::vector<AudioDeviceInfo> sourceStreams;
};

class AudioService {
public:
  explicit AudioService(ProcessRunner &runner);
  ~AudioService();

  void init();
  void refresh();
  void tick(uint64_t nowMs);
  uint64_t nextWakeupMs(uint64_t nowMs) const;

  void incrementVolume();
  void decrementVolume();
  void setSinkVolume(double v);
  void setSourceVolume(double v);
  void toggleSinkMute();
  void toggleSourceMute();
  void setDefaultSink(int id);
  void setDefaultSource(int id);
  void setNodeVolume(int id, double v);
  void toggleNodeMute(int id);

  const AudioState &state() const { return state_; }
  void setSnapshotState(const AudioState &s) { state_ = s; }

  std::function<void()> onChanged;
  std::function<void()> onVolumeAdjusted;

private:
  void parseVolumeLine(const std::string &out, double &vol, bool &muted);
  void parseStatus(const std::string &out);
  void flushSinkVolume();
  void flushSourceVolume();
  void flushNodeVolume(int id);

  ProcessRunner &runner_;
  AudioState state_{};
  uint64_t nextPollMs_ = 0;
  bool polling_ = false;
  bool sinkVolInFlight_ = false;
  bool hasPendingSinkVol_ = false;
  double pendingSinkVol_ = 0.0;
  bool sourceVolInFlight_ = false;
  bool hasPendingSourceVol_ = false;
  double pendingSourceVol_ = 0.0;
  bool nodeVolInFlight_ = false;
  bool hasPendingNodeVol_ = false;
  int pendingNodeId_ = -1;
  double pendingNodeVol_ = 0.0;
  std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

} // namespace lbar
