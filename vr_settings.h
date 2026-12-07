#pragma once

#include <openvr_driver.h>

#define STEAMVR_SETTINGS_SECTION_PLAYSTATION_VR2_EX "playstation_vr2_ex"

#define STEAMVR_SETTINGS_ENABLE_EYELID_ESTIMATION "enableEyelidEstimation"
#define STEAMVR_SETTINGS_ENABLE_STEAMVR_BRIGHTNESS "enableSteamVRBrightness"
#define STEAMVR_SETTINGS_DISABLE_CHAPERONE "disableChaperone"
#define STEAMVR_SETTINGS_DISABLE_OVERLAY "disableOverlay"
#define STEAMVR_SETTINGS_DISABLE_DIALOG "disableDialog"
#define STEAMVR_SETTINGS_DISABLE_SENSE "disableSense"
#define STEAMVR_SETTINGS_DISABLE_GAZE "disableGaze"

#define SETTING_ENABLE_EYELID_ESTIMATION_DEFAULT_VALUE false
#define SETTING_ENABLE_STEAMVR_BRIGHTNESS_DEFAULT_VALUE false
#define SETTING_DISABLE_CHAPERONE_DEFAULT_VALUE false
#define SETTING_DISABLE_OVERLAY_DEFAULT_VALUE false
#define SETTING_DISABLE_DIALOG_DEFAULT_VALUE false
#define SETTING_DISABLE_SENSE_DEFAULT_VALUE false
#define SETTING_DISABLE_GAZE_DEFAULT_VALUE false

// Gaze experiments (see gaze_filter.h).
// gazeSource: 0 = wearable combined gaze (original behaviour), 1 = headset "foveated" gaze.
#define STEAMVR_SETTINGS_GAZE_SOURCE "gazeSource"
#define STEAMVR_SETTINGS_GAZE_FILTER "gazeFilter"
#define STEAMVR_SETTINGS_GAZE_FILTER_MIN_CUTOFF "gazeFilterMinCutoff"
#define STEAMVR_SETTINGS_GAZE_FILTER_BETA "gazeFilterBeta"
#define STEAMVR_SETTINGS_GAZE_FILTER_DERIV_CUTOFF "gazeFilterDerivCutoff"
#define STEAMVR_SETTINGS_GAZE_STATS_LOG "gazeStatsLog"
// Upload <SteamVR config dir>/gaze_calibration_blob.bin (made by the experimental
// toolkit's UnitySetup) to the headset, the same way the experimental driver does.
#define STEAMVR_SETTINGS_GAZE_UPLOAD_CALIBRATION_BLOB "gazeUploadCalibrationBlob"
// Blink hold / spike rejection (see GazeStabilizer in gaze_filter.h).
#define STEAMVR_SETTINGS_GAZE_BLINK_HOLD "gazeBlinkHold"
#define STEAMVR_SETTINGS_GAZE_BLINK_SETTLE_MS "gazeBlinkSettleMs"
#define STEAMVR_SETTINGS_GAZE_SPIKE_REJECT_DEG "gazeSpikeRejectDeg"
// gazeFilterMode: 0 = One Euro, 1 = fixation (dead zone + time average).
#define STEAMVR_SETTINGS_GAZE_FILTER_MODE "gazeFilterMode"
#define STEAMVR_SETTINGS_GAZE_FIXATION_RADIUS_DEG "gazeFixationRadiusDeg"
#define STEAMVR_SETTINGS_GAZE_FIXATION_CONFIRM_FRAMES "gazeFixationConfirmFrames"
#define STEAMVR_SETTINGS_GAZE_FIXATION_AVERAGE_MS "gazeFixationAverageMs"

#define SETTING_GAZE_SOURCE_DEFAULT_VALUE 0
#define SETTING_GAZE_FILTER_DEFAULT_VALUE false
#define SETTING_GAZE_FILTER_MIN_CUTOFF_DEFAULT_VALUE 1.0f
#define SETTING_GAZE_FILTER_BETA_DEFAULT_VALUE 3.0f
#define SETTING_GAZE_FILTER_DERIV_CUTOFF_DEFAULT_VALUE 1.0f
#define SETTING_GAZE_STATS_LOG_DEFAULT_VALUE false
#define SETTING_GAZE_UPLOAD_CALIBRATION_BLOB_DEFAULT_VALUE true
#define SETTING_GAZE_BLINK_HOLD_DEFAULT_VALUE true
#define SETTING_GAZE_BLINK_SETTLE_MS_DEFAULT_VALUE 80.0f
#define SETTING_GAZE_SPIKE_REJECT_DEG_DEFAULT_VALUE 3.0f
#define SETTING_GAZE_FILTER_MODE_DEFAULT_VALUE 1
#define SETTING_GAZE_FIXATION_RADIUS_DEG_DEFAULT_VALUE 1.5f
#define SETTING_GAZE_FIXATION_CONFIRM_FRAMES_DEFAULT_VALUE 3
#define SETTING_GAZE_FIXATION_AVERAGE_MS_DEFAULT_VALUE 300.0f

namespace psvr2_toolkit {

  class VRSettings {
  public:
    static bool GetBool(const char *pchSettingsKey, bool defaultValue) {
      vr::EVRSettingsError error;
      bool value = vr::VRSettings()->GetBool(STEAMVR_SETTINGS_SECTION_PLAYSTATION_VR2_EX, pchSettingsKey, &error);
      if (error != vr::EVRSettingsError::VRSettingsError_None) {
        value = defaultValue;
      }
      return value;
    }

    static int GetInt32(const char *pchSettingsKey, int defaultValue) {
      vr::EVRSettingsError error;
      int value = vr::VRSettings()->GetInt32(STEAMVR_SETTINGS_SECTION_PLAYSTATION_VR2_EX, pchSettingsKey, &error);
      if (error != vr::EVRSettingsError::VRSettingsError_None) {
        value = defaultValue;
      }
      return value;
    }

    static float GetFloat(const char *pchSettingsKey, float defaultValue) {
      vr::EVRSettingsError error;
      float value = vr::VRSettings()->GetFloat(STEAMVR_SETTINGS_SECTION_PLAYSTATION_VR2_EX, pchSettingsKey, &error);
      if (error != vr::EVRSettingsError::VRSettingsError_None) {
        value = defaultValue;
      }
      return value;
    }

  };

} // psvr2_toolkit
