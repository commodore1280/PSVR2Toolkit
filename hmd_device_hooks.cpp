#ifdef OPENVR_EXTENSIONS_AVAILABLE
#include "psvr2_openvr_driver/openvr_ex/openvr_ex.h"
#endif

#include "driver_host_proxy.h"
#include "hmd2_gaze.h"
#include "hmd_device_hooks.h"
#include "hmd_driver_loader.h"
#include "hook_lib.h"
#include "vr_settings.h"
#include "util.h"
#include "gaze_filter.h"

#include <cmath>
#include <cstdint>
#include <cstring>

namespace psvr2_toolkit {
  void* (*CaesarManager__getInstance)();
  uint64_t (*CaesarManager__getIMUTimestampOffset)(void* thisptr, int64_t* hmdToHostOffset);
  void* (*ShareManager__getInstance)();
  void (*ShareManager__getIntConfig)(void* thisPtr, uint32_t configId, int64_t* outValue);
  void (*ShareManager__setIntConfig)(void* thisPtr, uint32_t configId, int64_t* value);

#ifdef OPENVR_EXTENSIONS_AVAILABLE
  void* g_pOpenVRExHandle = nullptr;
#endif
  vr::VRInputComponentHandle_t eyeTrackingComponent;
  int64_t currentBrightness;

  vr::EVRInitError (*sie__psvr2__HmdDevice__Activate)(void *, uint32_t) = nullptr;
  vr::EVRInitError sie__psvr2__HmdDevice__ActivateHook(void *thisptr, uint32_t unObjectId) {
    vr::EVRInitError result = sie__psvr2__HmdDevice__Activate(thisptr, unObjectId);
    vr::PropertyContainerHandle_t ulPropertyContainer = vr::VRProperties()->TrackedDeviceToPropertyContainer(unObjectId);

    // Tell SteamVR we want the chaperone visibility disabled if we're actually disabling the chaperone.
    if (VRSettings::GetBool(STEAMVR_SETTINGS_DISABLE_CHAPERONE, SETTING_DISABLE_CHAPERONE_DEFAULT_VALUE)) {
      vr::VRProperties()->SetBoolProperty(ulPropertyContainer, vr::Prop_DriverProvidedChaperoneVisibility_Bool, false);
    }

    // Tell SteamVR to allow runtime framerate changes.
    // SteamVR does not allow this feature on AMD GPUs, so this is NVIDIA-only currently.
    vr::VRProperties()->SetBoolProperty(ulPropertyContainer, vr::Prop_DisplaySupportsRuntimeFramerateChange_Bool, true);

    // Tell SteamVR to allow night mode setting.
    vr::VRProperties()->SetBoolProperty(ulPropertyContainer, vr::Prop_DisplayAllowNightMode_Bool, true);

    // Enable SteamVR brightness control if: opted in with setting, or settings overlay is disabled, or running on Wine
    bool enableSteamVRBrightness =
      VRSettings::GetBool(STEAMVR_SETTINGS_ENABLE_STEAMVR_BRIGHTNESS, SETTING_ENABLE_STEAMVR_BRIGHTNESS_DEFAULT_VALUE) ||
      VRSettings::GetBool(STEAMVR_SETTINGS_DISABLE_OVERLAY, SETTING_DISABLE_OVERLAY_DEFAULT_VALUE) ||
      Util::IsRunningOnWine();

    if (enableSteamVRBrightness) {
      // Tell SteamVR we support brightness controls.
      vr::VRProperties()->SetBoolProperty(ulPropertyContainer, vr::Prop_DisplaySupportsAnalogGain_Bool, true);
      vr::VRProperties()->SetFloatProperty(ulPropertyContainer, vr::Prop_DisplayMinAnalogGain_Float, 0.0f);
      vr::VRProperties()->SetFloatProperty(ulPropertyContainer, vr::Prop_DisplayMaxAnalogGain_Float, 1.0f);

      // Fill in brightness from PSVR2 config to SteamVR settings key.
      // Also, "analogGain" is stored as a gamma corrected value.
      ShareManager__getIntConfig(ShareManager__getInstance(), 2, &currentBrightness);
      vr::VRSettings()->SetFloat(vr::k_pch_SteamVR_Section, "analogGain", powf(static_cast<float>(currentBrightness) / 31.0f, 2.2f));

      // Set event handler for when brightness ("analogGain") changes.
      DriverHostProxy::Instance()->AddEventHandler([](vr::VREvent_t* event) {
        if (event->eventType == vr::EVREventType::VREvent_SteamVRSectionSettingChanged) {
          float currentFloatBrightness = powf(vr::VRSettings()->GetFloat(vr::k_pch_SteamVR_Section, "analogGain"), 1 / 2.2f);
          if (static_cast<int64_t>(ceilf(currentFloatBrightness * 31.0f)) != currentBrightness)
          {
            currentBrightness = static_cast<int64_t>(ceilf(currentFloatBrightness * 31.0f));
            ShareManager__setIntConfig(ShareManager__getInstance(), 2, &currentBrightness);
          }
        }
        });
    }

    // Tell SteamVR our dashboard scale.
    vr::VRProperties()->SetFloatProperty(ulPropertyContainer, vr::Prop_DashboardScale_Float, .9f);

    vr::VRProperties()->SetBoolProperty(ulPropertyContainer, vr::Prop_SupportsXrEyeGazeInteraction_Bool, true);

    if (vr::VRDriverInput())
    {
        vr::EVRInputError result = (vr::VRDriverInput())->CreateEyeTrackingComponent(ulPropertyContainer, "/eyetracking", &eyeTrackingComponent);
        if (result != vr::VRInputError_None) {
            vr::VRDriverLog()->Log("Failed to create eye tracking component.");
        }
    }
    else
    {
        vr::VRDriverLog()->Log("Failed to get driver input interface. Are you on the latest version of SteamVR?");
    }

#ifdef OPENVR_EXTENSIONS_AVAILABLE
    psvr2_toolkit::openvr_ex::OnHmdActivate(ulPropertyContainer, &g_pOpenVRExHandle);
#endif

    return result;
  }

  void (*sie__psvr2__HmdDevice__Deactivate)(void *) = nullptr;
  void sie__psvr2__HmdDevice__DeactivateHook(void *thisptr) {
    sie__psvr2__HmdDevice__Deactivate(thisptr);

#ifdef OPENVR_EXTENSIONS_AVAILABLE
    if (g_pOpenVRExHandle) {
      psvr2_toolkit::openvr_ex::OnHmdDeactivate(&g_pOpenVRExHandle);
    }
#endif
  }

  inline const int64_t GetHostTimestamp()
  {
    static LARGE_INTEGER frequency{};
    if (frequency.QuadPart == 0)
    {
      QueryPerformanceFrequency(&frequency);
    }

    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);

    return static_cast<int64_t>((static_cast<double>(now.QuadPart) /
        static_cast<double>(frequency.QuadPart)) * 1e6);
  }

  void HmdDeviceHooks::UpdateGaze(void* pData, size_t dwSize)
  {
      Hmd2GazeState* pGazeState = reinterpret_cast<Hmd2GazeState*>(pData);
      vr::VREyeTrackingData_t eyeTrackingData {};

      // Field mapping, checked against the newer, fully decoded struct in the experimental branch:
      //   timestamp21 | unk22 << 32               = wearable timestamp (int64, us)
      //   unk16                                   = user calibration id
      //   combined.timestamp | combined.unk06<<32 = foveated timestamp (int64, us)
      //   combined.unk07 (bits)                   = foveated frame counter
      //   combined.combinedGazeDirNormal          = foveated combined gaze direction
      const int64_t wearableUs = static_cast<int64_t>((static_cast<uint64_t>(pGazeState->unk22) << 32) | pGazeState->timestamp21);
      const int64_t foveatedUs =
          static_cast<int64_t>((static_cast<uint64_t>(static_cast<uint32_t>(pGazeState->combined.unk06)) << 32) | pGazeState->combined.timestamp);
      uint32_t foveatedFrame;
      memcpy(&foveatedFrame, &pGazeState->combined.unk07, sizeof(foveatedFrame));

      // Settings are re-read about once per second.
      struct GazeSettings {
        int source = SETTING_GAZE_SOURCE_DEFAULT_VALUE;
        bool filter = SETTING_GAZE_FILTER_DEFAULT_VALUE;
        float minCutoff = SETTING_GAZE_FILTER_MIN_CUTOFF_DEFAULT_VALUE;
        float beta = SETTING_GAZE_FILTER_BETA_DEFAULT_VALUE;
        float derivCutoff = SETTING_GAZE_FILTER_DERIV_CUTOFF_DEFAULT_VALUE;
        bool statsLog = SETTING_GAZE_STATS_LOG_DEFAULT_VALUE;
        bool blinkHold = SETTING_GAZE_BLINK_HOLD_DEFAULT_VALUE;
        float blinkSettleMs = SETTING_GAZE_BLINK_SETTLE_MS_DEFAULT_VALUE;
        float spikeRejectDeg = SETTING_GAZE_SPIKE_REJECT_DEG_DEFAULT_VALUE;
        int filterMode = SETTING_GAZE_FILTER_MODE_DEFAULT_VALUE;
        float fixationRadiusDeg = SETTING_GAZE_FIXATION_RADIUS_DEG_DEFAULT_VALUE;
        int fixationConfirmFrames = SETTING_GAZE_FIXATION_CONFIRM_FRAMES_DEFAULT_VALUE;
        float fixationAverageMs = SETTING_GAZE_FIXATION_AVERAGE_MS_DEFAULT_VALUE;
      };
      static GazeSettings settings;
      static int64_t lastSettingsReadUs = INT64_MIN;
      static OneEuroGazeFilter oneEuro;
      static FixationGazeFilter fixation;
      static GazeStabilizer stabilizer;
      static GazeStats stats;
      static uint32_t lastCalibrationId = 0xFFFFFFFF;
      static Hmd2Vector3 lastOrigin { 0.0f, 0.0f, 0.0f };

      if (lastSettingsReadUs == INT64_MIN || wearableUs - lastSettingsReadUs > 1000000 || wearableUs < lastSettingsReadUs) {
        GazeSettings previous = settings;
        settings.source = VRSettings::GetInt32(STEAMVR_SETTINGS_GAZE_SOURCE, SETTING_GAZE_SOURCE_DEFAULT_VALUE);
        settings.filter = VRSettings::GetBool(STEAMVR_SETTINGS_GAZE_FILTER, SETTING_GAZE_FILTER_DEFAULT_VALUE);
        settings.minCutoff = VRSettings::GetFloat(STEAMVR_SETTINGS_GAZE_FILTER_MIN_CUTOFF, SETTING_GAZE_FILTER_MIN_CUTOFF_DEFAULT_VALUE);
        settings.beta = VRSettings::GetFloat(STEAMVR_SETTINGS_GAZE_FILTER_BETA, SETTING_GAZE_FILTER_BETA_DEFAULT_VALUE);
        settings.derivCutoff = VRSettings::GetFloat(STEAMVR_SETTINGS_GAZE_FILTER_DERIV_CUTOFF, SETTING_GAZE_FILTER_DERIV_CUTOFF_DEFAULT_VALUE);
        settings.statsLog = VRSettings::GetBool(STEAMVR_SETTINGS_GAZE_STATS_LOG, SETTING_GAZE_STATS_LOG_DEFAULT_VALUE);
        settings.blinkHold = VRSettings::GetBool(STEAMVR_SETTINGS_GAZE_BLINK_HOLD, SETTING_GAZE_BLINK_HOLD_DEFAULT_VALUE);
        settings.blinkSettleMs = VRSettings::GetFloat(STEAMVR_SETTINGS_GAZE_BLINK_SETTLE_MS, SETTING_GAZE_BLINK_SETTLE_MS_DEFAULT_VALUE);
        settings.spikeRejectDeg = VRSettings::GetFloat(STEAMVR_SETTINGS_GAZE_SPIKE_REJECT_DEG, SETTING_GAZE_SPIKE_REJECT_DEG_DEFAULT_VALUE);
        settings.filterMode = VRSettings::GetInt32(STEAMVR_SETTINGS_GAZE_FILTER_MODE, SETTING_GAZE_FILTER_MODE_DEFAULT_VALUE);
        settings.fixationRadiusDeg = VRSettings::GetFloat(STEAMVR_SETTINGS_GAZE_FIXATION_RADIUS_DEG, SETTING_GAZE_FIXATION_RADIUS_DEG_DEFAULT_VALUE);
        settings.fixationConfirmFrames =
            VRSettings::GetInt32(STEAMVR_SETTINGS_GAZE_FIXATION_CONFIRM_FRAMES, SETTING_GAZE_FIXATION_CONFIRM_FRAMES_DEFAULT_VALUE);
        settings.fixationAverageMs = VRSettings::GetFloat(STEAMVR_SETTINGS_GAZE_FIXATION_AVERAGE_MS, SETTING_GAZE_FIXATION_AVERAGE_MS_DEFAULT_VALUE);
        if (previous.source != settings.source || previous.filter != settings.filter || previous.blinkHold != settings.blinkHold ||
            previous.filterMode != settings.filterMode) {
          oneEuro.Reset();
          fixation.Reset();
          stabilizer.Reset();
        }
        if (lastSettingsReadUs == INT64_MIN || previous.source != settings.source || previous.filter != settings.filter ||
            previous.filterMode != settings.filterMode || previous.fixationRadiusDeg != settings.fixationRadiusDeg ||
            previous.fixationConfirmFrames != settings.fixationConfirmFrames || previous.fixationAverageMs != settings.fixationAverageMs ||
            previous.minCutoff != settings.minCutoff || previous.beta != settings.beta || previous.blinkHold != settings.blinkHold ||
            previous.blinkSettleMs != settings.blinkSettleMs || previous.spikeRejectDeg != settings.spikeRejectDeg) {
          Util::DriverLog("[GazeSettings] source={} filter={} mode={} (0=OneEuro,1=fixation) fixation radius={}deg confirm={} average={}ms | "
                          "oneEuro minCutoff={} beta={} | blinkHold={} settle={}ms spikeReject={}deg",
                          settings.source, settings.filter, settings.filterMode, settings.fixationRadiusDeg, settings.fixationConfirmFrames,
                          settings.fixationAverageMs, settings.minCutoff, settings.beta, settings.blinkHold, settings.blinkSettleMs,
                          settings.spikeRejectDeg);
        }
        lastSettingsReadUs = wearableUs;
      }

      if (pGazeState->unk16 != lastCalibrationId) {
        lastCalibrationId = pGazeState->unk16;
        Util::DriverLog("[GazeStats] user calibration id is now {}", lastCalibrationId);
      }

      const auto& wd = pGazeState->combined.gazeDirNorm;
      const auto& fd = pGazeState->combined.combinedGazeDirNormal;
      const GazeVec3 wearableDir { wd.x, wd.y, wd.z };
      const GazeVec3 foveatedDir { fd.x, fd.y, fd.z };

      const bool useFoveated = settings.source == 1;
      const GazeVec3 rawDir = useFoveated ? foveatedDir : wearableDir;
      const double sampleSec = static_cast<double>(useFoveated ? foveatedUs : wearableUs) / 1e6;

      bool rawValid = pGazeState->combined.isGazeDirValid && GazeIsUnit(rawDir);

      // Blinks and half-closed eyes: the combined gaze can still be flagged valid
      // while one eye is already lost, and those frames are where the big jumps are.
      const bool blinking = (pGazeState->leftEye.isBlinkValid && pGazeState->leftEye.blink) ||
                            (pGazeState->rightEye.isBlinkValid && pGazeState->rightEye.blink);
      const bool eyesTracked = pGazeState->leftEye.isGazeDirValid && pGazeState->rightEye.isGazeDirValid;
      const bool stable = rawValid && !blinking && eyesTracked;

      GazeStabilizer::Result action =
          stabilizer.Process(rawDir, settings.blinkHold ? stable : rawValid, sampleSec, settings.blinkHold, settings.blinkSettleMs,
                             (settings.filter && settings.filterMode == 1) ? 0.0 : settings.spikeRejectDeg, 1000.0);

      bool valid = true;
      bool held = false;
      GazeVec3 outDir = rawDir;
      switch (action) {
        case GazeStabilizer::Result::Pass:
          if (settings.filter) {
            outDir = settings.filterMode == 1
                         ? fixation.Filter(rawDir, sampleSec, settings.fixationRadiusDeg, settings.fixationConfirmFrames, settings.fixationAverageMs)
                         : oneEuro.Filter(rawDir, sampleSec, settings.minCutoff, settings.beta, settings.derivCutoff);
          }
          stabilizer.SetOutput(outDir);
          break;
        case GazeStabilizer::Result::Snap:
          oneEuro.Reset();
          fixation.Reset();
          if (settings.filter) {
            outDir = settings.filterMode == 1
                         ? fixation.Filter(rawDir, sampleSec, settings.fixationRadiusDeg, settings.fixationConfirmFrames, settings.fixationAverageMs)
                         : oneEuro.Filter(rawDir, sampleSec, settings.minCutoff, settings.beta, settings.derivCutoff);
          }
          stabilizer.SetOutput(outDir);
          break;
        case GazeStabilizer::Result::Hold:
          held = true;
          break;
        case GazeStabilizer::Result::Invalid:
          valid = false;
          break;
      }

      static GazeVec3 lastOutDir { 0.0, 0.0, 1.0 };
      if (held) {
        outDir = lastOutDir;
      } else if (valid) {
        lastOutDir = outDir;
      }

      if (settings.statsLog) {
        stats.NoteFixationMoves(fixation.TakeMoveCount());
        if (stable && GazeIsUnit(wearableDir) && GazeIsUnit(foveatedDir)) {
          char line[640];
          if (stats.Add(static_cast<double>(wearableUs) / 1e6, wearableDir, foveatedDir, outDir, foveatedFrame, held, 2.0, line,
                        sizeof(line))) {
            vr::VRDriverLog()->Log(line);
          }
        } else {
          stats.NoteUnstable(blinking);
        }
      }

      eyeTrackingData.bActive = valid;
      eyeTrackingData.bTracked = valid;
      eyeTrackingData.bValid = valid;

      if (pGazeState->combined.isGazeOriginValid && stable) {
        lastOrigin = pGazeState->combined.gazeOriginMm;
      }
      const Hmd2Vector3& origin = (stable || !settings.blinkHold) ? pGazeState->combined.gazeOriginMm : lastOrigin;

      eyeTrackingData.vGazeOrigin = vr::HmdVector3_t { -origin.x / 1000.0f, origin.y / 1000.0f, -origin.z / 1000.0f };
      eyeTrackingData.vGazeTarget =
          vr::HmdVector3_t { static_cast<float>(-outDir.x), static_cast<float>(outDir.y), static_cast<float>(-outDir.z) };

      int64_t hmdToHostOffset;

      CaesarManager__getIMUTimestampOffset(CaesarManager__getInstance(), &hmdToHostOffset);

      // Use the full 64-bit wearable timestamp (as the experimental branch does) instead of
      // the low 32 bits of the foveated timestamp, which wrap around.
      double timeOffset = ((wearableUs + hmdToHostOffset) - GetHostTimestamp()) / 1e6;

      (vr::VRDriverInput())->UpdateEyeTrackingComponent(eyeTrackingComponent, &eyeTrackingData, timeOffset);

  #ifdef OPENVR_EXTENSIONS_AVAILABLE
      if (g_pOpenVRExHandle) {
        psvr2_toolkit::openvr_ex::OnHmdUpdate(&g_pOpenVRExHandle, pData, dwSize);
      }
  #endif
  }

  void HmdDeviceHooks::InstallHooks() {
    static HmdDriverLoader *pHmdDriverLoader = HmdDriverLoader::Instance();

    // sie::psvr2::HmdDevice::Activate
    HookLib::InstallHook(reinterpret_cast<void *>(pHmdDriverLoader->GetBaseAddress() + 0x19D1B0),
                         reinterpret_cast<void *>(sie__psvr2__HmdDevice__ActivateHook),
                         reinterpret_cast<void **>(&sie__psvr2__HmdDevice__Activate));

    // sie::psvr2::HmdDevice::Deactivate
    HookLib::InstallHook(reinterpret_cast<void *>(pHmdDriverLoader->GetBaseAddress() + 0x19EBF0),
                         reinterpret_cast<void *>(sie__psvr2__HmdDevice__DeactivateHook),
                         reinterpret_cast<void **>(&sie__psvr2__HmdDevice__Deactivate));

    CaesarManager__getInstance = decltype(CaesarManager__getInstance)(pHmdDriverLoader->GetBaseAddress() + 0x124c90);
    CaesarManager__getIMUTimestampOffset = decltype(CaesarManager__getIMUTimestampOffset)(pHmdDriverLoader->GetBaseAddress() + 0x1252e0);
    ShareManager__getInstance = decltype(ShareManager__getInstance)(pHmdDriverLoader->GetBaseAddress() + 0x15bbd0);
    ShareManager__getIntConfig = decltype(ShareManager__getIntConfig)(pHmdDriverLoader->GetBaseAddress() + 0x15d270);
    ShareManager__setIntConfig = decltype(ShareManager__setIntConfig)(pHmdDriverLoader->GetBaseAddress() + 0x15f3d0);
  }

} // psvr2_toolkit
