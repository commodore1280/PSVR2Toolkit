#pragma once

// Gaze source selection, One Euro smoothing and jitter statistics for PSVR2Toolkit.
// Drop this file into projects/psvr2_openvr_driver_ex/ (next to usb_thread_gaze.cpp).

#include <cmath>
#include <cstdint>
#include <cstdio>

namespace psvr2_toolkit {

struct GazeVec3 {
  double x, y, z;
};

inline GazeVec3 operator+(GazeVec3 a, GazeVec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline GazeVec3 operator-(GazeVec3 a, GazeVec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline GazeVec3 operator*(GazeVec3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }

inline double GazeDot(GazeVec3 a, GazeVec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline double GazeLength(GazeVec3 v) { return std::sqrt(GazeDot(v, v)); }

inline GazeVec3 GazeNormalize(GazeVec3 v) {
  double len = GazeLength(v);
  return len > 1e-9 ? v * (1.0 / len) : v;
}

// Angle between two directions, in degrees.
inline double GazeAngleDeg(GazeVec3 a, GazeVec3 b) {
  double d = GazeDot(GazeNormalize(a), GazeNormalize(b));
  if (d > 1.0) d = 1.0;
  if (d < -1.0) d = -1.0;
  return std::acos(d) * (180.0 / 3.14159265358979323846);
}

// A unit vector is plausible if its length is close to 1.
inline bool GazeIsUnit(GazeVec3 v) {
  double len = GazeLength(v);
  return len > 0.9 && len < 1.1;
}

// One Euro filter (Casiez et al. 2012) applied to a gaze direction.
// The speed term uses the magnitude of the direction's derivative, which for a
// unit vector is the angular speed in rad/s, so one cutoff is shared by all axes.
class OneEuroGazeFilter {
public:
  void Reset() { m_initialized = false; }

  GazeVec3 Filter(GazeVec3 dir, double timeSec, double minCutoffHz, double beta, double derivCutoffHz) {
    dir = GazeNormalize(dir);

    if (!m_initialized) {
      m_x = dir;
      m_dx = {0.0, 0.0, 0.0};
      m_t = timeSec;
      m_initialized = true;
      return m_x;
    }

    double dt = timeSec - m_t;
    if (dt <= 0.0) {
      return m_x; // Duplicate or out-of-order sample.
    }
    if (dt > 0.25) {
      // Long gap (tracking lost, headset off, blink storm): restart from this sample.
      m_initialized = false;
      return Filter(dir, timeSec, minCutoffHz, beta, derivCutoffHz);
    }
    m_t = timeSec;

    GazeVec3 rawDeriv = (dir - m_x) * (1.0 / dt);
    m_dx = m_dx + (rawDeriv - m_dx) * Alpha(derivCutoffHz, dt);

    double speed = GazeLength(m_dx); // rad/s
    double cutoff = minCutoffHz + beta * speed;

    m_x = GazeNormalize(m_x + (dir - m_x) * Alpha(cutoff, dt));
    return m_x;
  }

private:
  static double Alpha(double cutoffHz, double dt) {
    if (cutoffHz <= 0.0) return 1.0;
    double tau = 1.0 / (2.0 * 3.14159265358979323846 * cutoffHz);
    return 1.0 / (1.0 + tau / dt);
  }

  bool m_initialized = false;
  GazeVec3 m_x{};
  GazeVec3 m_dx{};
  double m_t = 0.0;
};

// Fixation filter: treats every sample within `radiusDeg` of the current fixation
// as "still looking at the same spot" and outputs a time average of those samples
// (exponential, time constant `averageMs`), so tracker noise inside the radius
// never moves the output by more than a slow drift. The fixation moves only when
// `confirmFrames` consecutive samples land outside the radius and close to each
// other (within the radius of their own average); the output then jumps straight
// to their average. A one- or two-frame glitch therefore never moves the output.
class FixationGazeFilter {
public:
  void Reset() {
    m_initialized = false;
    m_candidateCount = 0;
  }

  // Number of confirmed fixation moves since the last call.
  uint32_t TakeMoveCount() {
    uint32_t n = m_moves;
    m_moves = 0;
    return n;
  }

  GazeVec3 Filter(GazeVec3 dir, double timeSec, double radiusDeg, int confirmFrames, double averageMs) {
    dir = GazeNormalize(dir);
    if (confirmFrames < 1) confirmFrames = 1;

    if (!m_initialized) {
      m_center = dir;
      m_t = timeSec;
      m_candidateCount = 0;
      m_initialized = true;
      return m_center;
    }

    double dt = timeSec - m_t;
    if (dt <= 0.0) {
      return m_center;
    }
    m_t = timeSec;

    if (GazeAngleDeg(dir, m_center) <= radiusDeg) {
      // Same fixation: average in.
      m_candidateCount = 0;
      double alpha = averageMs > 0.0 ? 1.0 - std::exp(-dt * 1000.0 / averageMs) : 1.0;
      m_center = GazeNormalize(m_center + (dir - m_center) * alpha);
      return m_center;
    }

    // Outside the fixation: collect a candidate for a new one.
    if (m_candidateCount == 0 || dt > 0.1 || GazeAngleDeg(dir, GazeNormalize(m_candidateSum)) > radiusDeg) {
      m_candidateSum = dir;
      m_candidateCount = 1;
    } else {
      m_candidateSum = m_candidateSum + dir;
      m_candidateCount++;
    }

    if (m_candidateCount >= confirmFrames) {
      m_center = GazeNormalize(m_candidateSum);
      m_candidateCount = 0;
      m_moves++;
    }
    return m_center;
  }

private:
  bool m_initialized = false;
  GazeVec3 m_center{};
  double m_t = 0.0;
  GazeVec3 m_candidateSum{};
  int m_candidateCount = 0;
  uint32_t m_moves = 0;
};

// Sits in front of the smoothing filter and deals with the tracker's large
// glitches, which a smoothing filter passes through because they look like fast
// eye movements:
//  - Blink hold: while either eye blinks or loses tracking, keep reporting the
//    last good gaze (instead of an invalid gaze, which some foveated renderers
//    answer by jumping the focus area to the centre), and keep holding for
//    `settleMs` after the eyes reopen, when the tracker is still unreliable.
//  - Spike rejection: a sample more than `spikeDeg` away from the current output
//    is accepted only when the next sample lands close to it (a real saccade
//    lands and stays; a glitch comes straight back). Accepted jumps snap the
//    output to the new point instead of sliding there.
class GazeStabilizer {
public:
  enum class Result {
    Pass,    // Feed `dir` to the smoothing filter as usual.
    Snap,    // Confirmed large jump: reset the smoothing filter and output `dir`.
    Hold,    // Output the last good gaze.
    Invalid  // Nothing good to show (no good gaze yet, or held too long).
  };

  void Reset() {
    m_hasGood = false;
    m_hasCandidate = false;
    m_unstableSince = -1.0;
    m_stableSince = -1.0;
  }

  // Remember the gaze that was actually sent, so holds repeat it.
  void SetOutput(GazeVec3 output) {
    m_lastGood = output;
    m_hasGood = true;
  }

  Result Process(GazeVec3 dir, bool stable, double timeSec, bool blinkHold, double settleMs, double spikeDeg,
                 double maxHoldMs) {
    if (!blinkHold && !stable) {
      return Result::Invalid; // Original behaviour.
    }

    if (!stable) {
      m_hasCandidate = false;
      m_stableSince = -1.0;
      if (m_unstableSince < 0.0) m_unstableSince = timeSec;
      return HoldOrInvalid(timeSec, maxHoldMs);
    }

    if (blinkHold && m_unstableSince >= 0.0) {
      // Eyes just reopened: wait for the tracker to settle.
      if (m_stableSince < 0.0) m_stableSince = timeSec;
      if ((timeSec - m_stableSince) * 1000.0 < settleMs) {
        return HoldOrInvalid(timeSec, maxHoldMs);
      }
      m_unstableSince = -1.0;
      m_stableSince = -1.0;
      if (m_hasGood && spikeDeg > 0.0 && GazeAngleDeg(dir, m_lastGood) > spikeDeg) {
        return Result::Snap; // Eyes moved during the blink.
      }
    }

    if (!m_hasGood) {
      return Result::Snap;
    }

    if (spikeDeg > 0.0 && GazeAngleDeg(dir, m_lastGood) > spikeDeg) {
      if (m_hasCandidate && GazeAngleDeg(dir, m_candidate) < spikeDeg * 0.5) {
        m_hasCandidate = false;
        return Result::Snap;
      }
      m_candidate = dir;
      m_hasCandidate = true;
      return Result::Hold;
    }

    m_hasCandidate = false;
    return Result::Pass;
  }

private:
  Result HoldOrInvalid(double timeSec, double maxHoldMs) {
    if (!m_hasGood) return Result::Invalid;
    if (m_unstableSince >= 0.0 && (timeSec - m_unstableSince) * 1000.0 > maxHoldMs) return Result::Invalid;
    return Result::Hold;
  }

  bool m_hasGood = false;
  GazeVec3 m_lastGood{};
  bool m_hasCandidate = false;
  GazeVec3 m_candidate{};
  double m_unstableSince = -1.0;
  double m_stableSince = -1.0;
};

// Collects statistics over a window and formats one log line.
// "jitter" is the RMS of the angle between consecutive samples: stare at one
// point while it runs and it is mostly tracker noise.
class GazeStats {
public:
  // Call for every sample the headset marked invalid or blinking (not passed to Add).
  void NoteUnstable(bool blink) {
    m_unstable++;
    if (blink) m_blink++;
  }

  void NoteFixationMoves(uint32_t n) { m_fixMoves += n; }

  // Returns true and fills `line` when a window of `windowSec` is complete.
  // `held` is true when the stabilizer kept the previous output for this sample.
  bool Add(double timeSec, GazeVec3 wearable, GazeVec3 foveated, GazeVec3 output, uint32_t foveatedFrame, bool held,
           double windowSec, char *line, size_t lineSize) {
    if (held) m_held++;
    if (m_count == 0) {
      m_start = timeSec;
    } else {
      double w = GazeAngleDeg(wearable, m_prevWear);
      double f = GazeAngleDeg(foveated, m_prevFov);
      double o = GazeAngleDeg(output, m_prevOut);
      m_sumSqWear += w * w;
      m_sumSqFov += f * f;
      m_sumSqOut += o * o;
      if (w > 2.0) m_rawJumps++;
      if (o > 2.0) m_outJumps++;
      m_steps++;
      if (foveatedFrame != m_prevFovFrame) m_fovFrames++;
    }

    double diff = GazeAngleDeg(wearable, foveated);
    m_sumDiff += diff;
    if (diff > m_maxDiff) m_maxDiff = diff;

    m_prevWear = wearable;
    m_prevFov = foveated;
    m_prevOut = output;
    m_prevFovFrame = foveatedFrame;
    m_count++;

    double elapsed = timeSec - m_start;
    if (elapsed < windowSec || m_steps == 0) {
      return false;
    }

    std::snprintf(line, lineSize,
                  "[GazeStats] %.0f Hz (foveated frames %.0f/s) | jitter RMS deg: wearable %.3f, foveated %.3f, output %.3f | "
                  "jumps>2deg raw %u, output %u | fixation moves %u | invalid %u (blink %u), held %u | "
                  "wearable-vs-foveated mean %.3f deg, max %.3f deg\n",
                  m_count / elapsed, m_fovFrames / elapsed, std::sqrt(m_sumSqWear / m_steps), std::sqrt(m_sumSqFov / m_steps),
                  std::sqrt(m_sumSqOut / m_steps), m_rawJumps, m_outJumps, m_fixMoves, m_unstable, m_blink, m_held, m_sumDiff / m_count,
                  m_maxDiff);

    *this = GazeStats{};
    return true;
  }

private:
  uint32_t m_unstable = 0, m_blink = 0, m_held = 0, m_rawJumps = 0, m_outJumps = 0, m_fixMoves = 0;
  double m_start = 0.0;
  uint32_t m_count = 0;
  uint32_t m_steps = 0;
  uint32_t m_fovFrames = 0;
  uint32_t m_prevFovFrame = 0;
  double m_sumSqWear = 0.0, m_sumSqFov = 0.0, m_sumSqOut = 0.0;
  double m_sumDiff = 0.0, m_maxDiff = 0.0;
  GazeVec3 m_prevWear{}, m_prevFov{}, m_prevOut{};
};

} // namespace psvr2_toolkit
