// CabAlign - OpenXR API layer for Visual Pinball X
//
// Re-aligns the VR table to a physical cabinet without controllers, using either
//  - Quest hand tracking (both index fingertips on two marks of the lockbar), or
//  - two printed markers (ArUco / AprilTag / QR) fixed on the cabinet (XR_EXT_spatial_marker_tracking).
//
// Principle: the layer sits between VPX and the OpenXR runtime and applies a rigid correction D
// (yaw + translation) to every reference space VPX creates (LOCAL / STAGE / LOCAL_FLOOR):
//     pose_seen_by_vpx = D * pose_raw
// 1. "Reference" (long press): user has aligned the table manually. The cabinet pose M0 (raw) is measured
//    from two points (left/right) and A0 = D * M0 is stored (separately for hands and for markers).
// 2. "Align" (short press, or automatically at start with markers): cabinet is measured again (M1) and
//    D = A0 * inverse(M1), so the cabinet appears to VPX exactly where it was at reference time.
//    VPX settings are never touched.
//
// Build: see build.bat (llvm-mingw clang++). License: MIT.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>

#include <d3d11.h>
#include <d3d11_4.h>
#include <objbase.h>
#define XR_USE_GRAPHICS_API_D3D11
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include <openxr/openxr_loader_negotiation.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

#include "cabinet.h"

#define LAYER_NAME "XR_APILAYER_VPX_cabalign"

// ---------------------------------------------------------------------------------------------------------------------
// Small math

struct Vec3 { float x = 0, y = 0, z = 0; };
struct Quat { float x = 0, y = 0, z = 0, w = 1; };
struct Pose { Quat q; Vec3 p; };

static Vec3 add(Vec3 a, Vec3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
static Vec3 sub(Vec3 a, Vec3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
static Vec3 scale(Vec3 a, float s) { return { a.x * s, a.y * s, a.z * s }; }
static float len(Vec3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
static Quat qmul(Quat a, Quat b)
{
   return { a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
      a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z };
}
static Quat qconj(Quat a) { return { -a.x, -a.y, -a.z, a.w }; }
static Vec3 qrot(Quat q, Vec3 v)
{
   const Quat r = qmul(qmul(q, Quat { v.x, v.y, v.z, 0 }), qconj(q));
   return { r.x, r.y, r.z };
}
static Pose compose(const Pose& a, const Pose& b) { return { qmul(a.q, b.q), add(qrot(a.q, b.p), a.p) }; }
static Pose inverse(const Pose& a)
{
   const Quat iq = qconj(a.q);
   return { iq, scale(qrot(iq, a.p), -1.f) };
}
static Quat yawQuat(float yaw) { return { 0, std::sin(yaw * 0.5f), 0, std::cos(yaw * 0.5f) }; }
static float quatYaw(Quat q)
{
   // yaw of a (nearly) pure Y rotation
   const Vec3 x = qrot(q, { 1, 0, 0 });
   return std::atan2(-x.z, x.x);
}
static Pose fromXr(const XrPosef& p) { return { { p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w }, { p.position.x, p.position.y, p.position.z } }; }
static XrPosef toXr(const Pose& p)
{
   XrPosef r;
   r.orientation = { p.q.x, p.q.y, p.q.z, p.q.w };
   r.position = { p.p.x, p.p.y, p.p.z };
   return r;
}
static XrVector3f rotXr(Quat q, const XrVector3f& v)
{
   const Vec3 r = qrot(q, { v.x, v.y, v.z });
   return { r.x, r.y, r.z };
}
static bool isIdentity(const Pose& p) { return std::fabs(p.q.w) > 0.9999999f && len(p.p) < 1e-6f; }
static constexpr float RAD2DEG = 57.29578f;

// ---------------------------------------------------------------------------------------------------------------------
// Logging, config, sounds

static std::string g_dir; // directory of this DLL, with trailing backslash
static std::mutex g_logMutex;

static void Log(const char* fmt, ...)
{
   std::lock_guard lock(g_logMutex);
   FILE* f = fopen((g_dir + "CabAlign.log").c_str(), "a");
   if (!f)
      return;
   SYSTEMTIME st;
   GetLocalTime(&st);
   fprintf(f, "%04d-%02d-%02d %02d:%02d:%02d.%03d  ", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
   va_list ap;
   va_start(ap, fmt);
   vfprintf(f, fmt, ap);
   va_end(ap);
   fputc('\n', f);
   fclose(f);
}

enum class Mode { Hands, Markers, Auto, Controller };
// Controller mode: the left controller fixed to the cabinet takes the place of the two markers (source 1). Its pose
// is turned into two points this far apart; the odd width keeps marker and controller references from being mixed up.
static constexpr float kCtWidth = 1.0f;
enum class MarkerType { Aruco, AprilTag, QrCode };

struct Config
{
   int key = VK_F9;             // keyboard key (virtual key code), 0 = off
   int alignKey = VK_F8;        // align only (never stores), 0 = off
   int joyId = -1;              // winmm joystick index (0..15), -1 = off
   int joyButton = 0;           // 1-based button number as shown by Windows
   float longPress = 3.f;       // seconds held for "store reference"
   float settle = 1.0f;         // seconds to wait after the press before sampling
   float sample = 1.5f;         // seconds of sampling
   float maxSpreadCm = 1.0f;    // max allowed point jitter (std dev) during sampling
   int gesture = 1;                  // hand gesture trigger: both index fingers pointing, still, on the lockbar
   bool gesturePointing = true;      // require the pointing pose (other fingers curled)
   float gestureAlign = 2.0f;        // seconds held -> align
   float gestureReference = 6.0f;    // seconds held -> store reference
   int showHands = 1;
   int checkKey = VK_F7;             // toggles the passthrough check windows at the virtual lockbar
   float checkWindowCm = 8.f;        // size of each window
   int checkFront = 1;               // also windows on the cabinet front below the lockbar
   float frontDropCm = 6.f;          // front windows: center below the lockbar top
   float frontOutCm = 3.f;           // front windows: towards the player from the lockbar line (VPX anchor only)
   int checkAnchor = 1;              // 1 = windows on the real (learned) lockbar, 0 = on VPX's nominal lockbar
   float topInsetCm = 3.f;           // real anchor: top windows this far behind the learned front edge
   float learnSeconds = 3.f;         // check key held this long -> learn the real lockbar
   float lbAdjRightCm = 0, lbAdjUpCm = 0, lbAdjTowardCm = 0, lbAdjYawDeg = 0, lbAdjPitchDeg = 0, lbAdjRollDeg = 0; // manual fine tuning of the learned lockbar
   float maxWidthDiffCm = 3.0f; // max allowed difference of left-right distance vs reference
   bool sound = true;
   std::string process = "vpinballx"; // only active in processes whose exe name starts with this (case insensitive)

   Mode mode = Mode::Auto;
   MarkerType markerType = MarkerType::QrCode;
   int arucoDict = XR_SPATIAL_MARKER_ARUCO_DICT_4X4_50_EXT;
   int aprilDict = XR_SPATIAL_MARKER_APRIL_TAG_DICT_36H11_EXT;
   int leftId = 0, rightId = 1;           // ArUco / AprilTag ids
   std::string leftText = "HANDALIGN-L";  // QR code contents
   std::string rightText = "HANDALIGN-R";
   float markerSizeCm = 8.f;              // printed edge length of the black square, 0 = let the runtime estimate
   bool autoAlign = true;                 // align automatically with markers when a session starts
   float autoAlignTimeout = 60.f;         // seconds after session start during which auto align is attempted, 0 = until it succeeds
   bool gestureSave = false;              // storing with the hand gesture (F9 can always store)
   bool realignOnResume = true;           // align again when the headset is put back on
   float resumeDelay = 1.5f;              // seconds after putting it on before the codes are measured (tracking settles)

   int controllerTest = 0;                // diagnostic: log how the left controller is tracked (src/controllertest.h)
   int uiOnModel = 1;                     // launcher / menu fixed to the learned lockbar (the wireframe) instead of the F6 viewpoint
   float uiEyeRightCm = 0, uiEyeUpCm = 60.f, uiEyeTowardCm = 30.f; // assumed eye position, from the lockbar's top front edge middle
   int uiOnRails = 1;                     // menu lies flat on the plane of the side rails (needs UiOnModel)
   float uiRailAlongCm = 15.f, uiRailDistanceCm = 100.f; // menu middle along the rails / VPX's distance eye -> menu
   bool uiAnchor = true;                  // place the VPX launcher / menu panel at a stored position
   std::string vpxIni = "%APPDATA%\\VPinballX\\10.9\\VPinballX.ini"; // to notice VPX room recentering
   int cabModel = 1;                      // wireframe of the cabinet front, shown together with the check windows
   float cabWidthCm = 0;                  // 0 = width of the learned / VPX lockbar
   float cabWindowCm = 6.f;               // passthrough window around each button, 0 = off
   cab::Dim cab;
   bool fitLockbar = true; // controller mode: every table is put with its VPX lockbar onto the real lockbar
   float cabCtrlBackCm = 10.f, cabCtrlUpCm = 4.f; // controller behind the lockbar front edge / above its top
   int debug = 1;                         // 0 = no panel, 1 = panel after events / while measuring / setup incomplete, 2 = always
   float uiMaxDistance = 1.0f;            // ignore the stored UI viewpoint when the head is farther away than this (m)
   int uiKey = VK_F6;                     // short press = store current head as UI viewpoint, long press = forget it
} g_cfg;

static float IniFloat(const std::string& ini, const char* key, float def)
{
   char buf[64];
   char defs[64];
   snprintf(defs, sizeof(defs), "%g", def);
   GetPrivateProfileStringA("CabAlign", key, defs, buf, sizeof(buf), ini.c_str());
   for (char* p = buf; *p; ++p)
      if (*p == ',') *p = '.';   // accept German decimal comma (7,2)
   return (float)atof(buf);
}
static std::string IniString(const std::string& ini, const char* key, const char* def)
{
   char buf[256];
   GetPrivateProfileStringA("CabAlign", key, def, buf, sizeof(buf), ini.c_str());
   return buf;
}
static std::string lower(std::string s)
{
   for (auto& c : s)
      c = (char)tolower((unsigned char)c);
   return s;
}

static void LoadConfig()
{
   const std::string ini = g_dir + "CabAlign.ini";
   g_cfg.key = (int)strtol(IniString(ini, "Key", "0x78").c_str(), nullptr, 0);
   g_cfg.joyId = GetPrivateProfileIntA("CabAlign", "JoystickId", -1, ini.c_str());
   g_cfg.joyButton = GetPrivateProfileIntA("CabAlign", "JoystickButton", 0, ini.c_str());
   g_cfg.longPress = IniFloat(ini, "LongPressSeconds", 3.f);
   g_cfg.settle = IniFloat(ini, "SettleSeconds", 1.f);
   g_cfg.sample = IniFloat(ini, "SampleSeconds", 1.5f);
   g_cfg.maxSpreadCm = IniFloat(ini, "MaxSpreadCm", 1.f);
   g_cfg.maxWidthDiffCm = IniFloat(ini, "MaxWidthDiffCm", 3.f);
   g_cfg.gesture = GetPrivateProfileIntA("CabAlign", "Gesture", 1, ini.c_str());
   g_cfg.showHands = GetPrivateProfileIntA("CabAlign", "ShowHands", 1, ini.c_str());
   g_cfg.checkKey = (int)strtol(IniString(ini, "CheckKey", "0x76").c_str(), nullptr, 0);
   g_cfg.checkWindowCm = IniFloat(ini, "CheckWindowCm", 8.f);
   g_cfg.checkFront = GetPrivateProfileIntA("CabAlign", "CheckFront", 1, ini.c_str());
   g_cfg.frontDropCm = IniFloat(ini, "FrontDropCm", 6.f);
   g_cfg.frontOutCm = IniFloat(ini, "FrontOutCm", 3.f);
   g_cfg.checkAnchor = GetPrivateProfileIntA("CabAlign", "CheckAnchor", 1, ini.c_str());
   g_cfg.topInsetCm = IniFloat(ini, "TopInsetCm", 3.f);
   g_cfg.learnSeconds = IniFloat(ini, "LockbarLearnSeconds", 3.f);
   g_cfg.lbAdjRightCm = IniFloat(ini, "LockbarAdjustRightCm", 0.f);
   g_cfg.lbAdjUpCm = IniFloat(ini, "LockbarAdjustUpCm", 0.f);
   g_cfg.lbAdjTowardCm = IniFloat(ini, "LockbarAdjustTowardPlayerCm", 0.f);
   g_cfg.lbAdjYawDeg = IniFloat(ini, "LockbarAdjustYawDeg", 0.f);
   g_cfg.lbAdjPitchDeg = IniFloat(ini, "LockbarAdjustPitchDeg", 0.f);
   g_cfg.lbAdjRollDeg = IniFloat(ini, "LockbarAdjustRollDeg", 0.f);
   g_cfg.gesturePointing = GetPrivateProfileIntA("CabAlign", "GesturePointing", 1, ini.c_str()) != 0;
   g_cfg.gestureAlign = IniFloat(ini, "GestureAlignSeconds", 2.f);
   g_cfg.gestureReference = IniFloat(ini, "GestureReferenceSeconds", 6.f);
   g_cfg.sound = GetPrivateProfileIntA("CabAlign", "Sound", 1, ini.c_str()) != 0;
   g_cfg.process = lower(IniString(ini, "Process", "vpinballx"));

   const std::string mode = lower(IniString(ini, "Mode", "auto"));
   g_cfg.mode = mode == "hands" ? Mode::Hands : mode == "markers" ? Mode::Markers : mode == "controller" ? Mode::Controller : Mode::Auto;
   const std::string mt = lower(IniString(ini, "MarkerType", "qr"));
   g_cfg.markerType = mt == "apriltag" ? MarkerType::AprilTag : mt == "qr" ? MarkerType::QrCode : MarkerType::Aruco;
   const std::string ad = lower(IniString(ini, "ArucoDict", "4x4_50"));
   static const char* arucoNames[] = { "4x4_50", "4x4_100", "4x4_250", "4x4_1000", "5x5_50", "5x5_100", "5x5_250", "5x5_1000", "6x6_50", "6x6_100",
      "6x6_250", "6x6_1000", "7x7_50", "7x7_100", "7x7_250", "7x7_1000" };
   for (int i = 0; i < 16; i++)
      if (ad == arucoNames[i])
         g_cfg.arucoDict = i + 1;
   const std::string pd = lower(IniString(ini, "AprilTagDict", "36h11"));
   g_cfg.aprilDict = pd == "16h5" ? 1 : pd == "25h9" ? 2 : pd == "36h10" ? 3 : 4;
   g_cfg.leftId = GetPrivateProfileIntA("CabAlign", "LeftMarkerId", 0, ini.c_str());
   g_cfg.rightId = GetPrivateProfileIntA("CabAlign", "RightMarkerId", 1, ini.c_str());
   g_cfg.leftText = IniString(ini, "LeftQrText", "HANDALIGN-L");
   g_cfg.rightText = IniString(ini, "RightQrText", "HANDALIGN-R");
   g_cfg.markerSizeCm = IniFloat(ini, "MarkerSizeCm", 8.f);
   g_cfg.autoAlign = GetPrivateProfileIntA("CabAlign", "AutoAlign", 1, ini.c_str()) != 0;
   g_cfg.autoAlignTimeout = IniFloat(ini, "AutoAlignTimeoutSeconds", 60.f);
   g_cfg.gestureSave = GetPrivateProfileIntA("CabAlign", "GestureSave", 0, ini.c_str()) != 0;
   g_cfg.realignOnResume = GetPrivateProfileIntA("CabAlign", "RealignOnResume", 1, ini.c_str()) != 0;
   g_cfg.resumeDelay = IniFloat(ini, "ResumeDelaySeconds", 1.5f);
   g_cfg.controllerTest = GetPrivateProfileIntA("CabAlign", "ControllerTest", 0, ini.c_str());
   g_cfg.fitLockbar = GetPrivateProfileIntA("CabAlign", "AlignToLockbar", 1, ini.c_str()) != 0;
   g_cfg.uiOnModel = GetPrivateProfileIntA("CabAlign", "UiOnModel", 1, ini.c_str());
   g_cfg.uiEyeRightCm = IniFloat(ini, "UiModelRightCm", 0.f);
   g_cfg.uiEyeUpCm = IniFloat(ini, "UiModelUpCm", 60.f);
   g_cfg.uiEyeTowardCm = IniFloat(ini, "UiModelTowardPlayerCm", 30.f);
   g_cfg.uiOnRails = GetPrivateProfileIntA("CabAlign", "UiOnRails", 1, ini.c_str());
   g_cfg.uiRailAlongCm = IniFloat(ini, "UiRailAlongCm", 15.f);
   g_cfg.uiRailDistanceCm = IniFloat(ini, "UiRailDistanceCm", 100.f);
   g_cfg.uiAnchor = GetPrivateProfileIntA("CabAlign", "UiAnchor", 1, ini.c_str()) != 0;
   g_cfg.uiMaxDistance = IniFloat(ini, "UiMaxDistanceM", 1.0f);
   g_cfg.debug = GetPrivateProfileIntA("CabAlign", "Debug", 1, ini.c_str());
   g_cfg.cabModel = GetPrivateProfileIntA("CabAlign", "CabinetModel", 1, ini.c_str());
   g_cfg.cabWidthCm = IniFloat(ini, "CabWidthCm", 0.f);
   g_cfg.cabCtrlBackCm = IniFloat(ini, "CabControllerBackCm", 10.f);
   g_cfg.cabCtrlUpCm = IniFloat(ini, "CabControllerUpCm", 4.f);
   g_cfg.cabWindowCm = IniFloat(ini, "CabWindowCm", 6.f);
   {
      cab::Dim& c = g_cfg.cab;
      const std::pair<const char*, float*> dims[] = { { "CabLockbarDepthCm", &c.lockbarDepth }, { "CabLockbarHeightCm", &c.lockbarHeight },
         { "CabFrontHeightCm", &c.frontHeight }, { "CabFrontSetbackCm", &c.frontSetback }, { "CabRailLengthCm", &c.railLength },
         { "CabRailAngleDeg", &c.railAngle }, { "CabRailWidthCm", &c.railWidth }, { "CabFlipperBackCm", &c.flipperBack }, { "CabFlipperDownCm", &c.flipperDown },
         { "CabStartRightCm", &c.startRight }, { "CabStartDownCm", &c.startDown }, { "CabPlungerRightCm", &c.plungerRight },
         { "CabPlungerDownCm", &c.plungerDown }, { "CabButtonCm", &c.button }, { "CabLineCm", &c.line } };
      for (const auto& [key, value] : dims)
         *value = IniFloat(ini, key, *value);
   }
   g_cfg.vpxIni = IniString(ini, "VpxIni", g_cfg.vpxIni.c_str());
   g_cfg.uiKey = (int)strtol(IniString(ini, "UiKey", "0x75").c_str(), nullptr, 0);
   g_cfg.alignKey = (int)strtol(IniString(ini, "AlignKey", "0x77").c_str(), nullptr, 0);
   if (g_cfg.uiKey == g_cfg.alignKey)
      g_cfg.uiKey = 0; // aligning has priority
}

enum class Sound { Start, Reference, Aligned, Error };
static void PlaySoundAsync(Sound s)
{
   if (!g_cfg.sound)
      return;
   std::thread([s]() {
      switch (s)
      {
      case Sound::Start: Beep(880, 120); break;
      case Sound::Aligned: Beep(988, 100); Beep(1319, 160); break;
      case Sound::Reference: Beep(784, 100); Beep(988, 100); Beep(1319, 220); break;
      case Sound::Error: Beep(220, 600); break;
      }
   }).detach();
}

// ---------------------------------------------------------------------------------------------------------------------
// State

static bool g_active = false;          // layer enabled for this process
static bool g_handExtEnabled = false;  // XR_EXT_hand_tracking enabled on the instance
static bool g_markerExtEnabled = false; // XR_EXT_future + XR_EXT_spatial_entity + XR_EXT_spatial_marker_tracking enabled
static XrInstance g_instance = XR_NULL_HANDLE;
static XrSystemId g_systemId = XR_NULL_SYSTEM_ID;

static PFN_xrGetInstanceProcAddr next_xrGetInstanceProcAddr = nullptr;
static PFN_xrDestroyInstance next_xrDestroyInstance = nullptr;
static PFN_xrGetSystem next_xrGetSystem = nullptr;
static PFN_xrCreateSession next_xrCreateSession = nullptr;
static PFN_xrDestroySession next_xrDestroySession = nullptr;
static PFN_xrCreateReferenceSpace next_xrCreateReferenceSpace = nullptr;
static PFN_xrDestroySpace next_xrDestroySpace = nullptr;
static PFN_xrLocateViews next_xrLocateViews = nullptr;
static PFN_xrLocateSpace next_xrLocateSpace = nullptr;
static PFN_xrEndFrame next_xrEndFrame = nullptr;
static PFN_xrPollEvent next_xrPollEvent = nullptr;
static PFN_xrCreateHandTrackerEXT next_xrCreateHandTrackerEXT = nullptr;
static PFN_xrDestroyHandTrackerEXT next_xrDestroyHandTrackerEXT = nullptr;
static PFN_xrLocateHandJointsEXT next_xrLocateHandJointsEXT = nullptr;

static PFN_xrPollFutureEXT next_xrPollFutureEXT = nullptr;
static PFN_xrEnumerateSpatialCapabilitiesEXT next_xrEnumerateSpatialCapabilitiesEXT = nullptr;
static PFN_xrEnumerateSpatialCapabilityFeaturesEXT next_xrEnumerateSpatialCapabilityFeaturesEXT = nullptr;
static PFN_xrCreateSpatialContextAsyncEXT next_xrCreateSpatialContextAsyncEXT = nullptr;
static PFN_xrCreateSpatialContextCompleteEXT next_xrCreateSpatialContextCompleteEXT = nullptr;
static PFN_xrDestroySpatialContextEXT next_xrDestroySpatialContextEXT = nullptr;
static PFN_xrCreateSpatialDiscoverySnapshotAsyncEXT next_xrCreateSpatialDiscoverySnapshotAsyncEXT = nullptr;
static PFN_xrCreateSpatialDiscoverySnapshotCompleteEXT next_xrCreateSpatialDiscoverySnapshotCompleteEXT = nullptr;
static PFN_xrQuerySpatialComponentDataEXT next_xrQuerySpatialComponentDataEXT = nullptr;
static PFN_xrDestroySpatialSnapshotEXT next_xrDestroySpatialSnapshotEXT = nullptr;
static PFN_xrGetSpatialBufferStringEXT next_xrGetSpatialBufferStringEXT = nullptr;

static std::mutex g_mutex;                 // protects g_corrected, g_D and the stored references
static std::unordered_set<uint64_t> g_corrected; // app reference spaces that get the correction
static XrReferenceSpaceType g_appSpaceType = XR_REFERENCE_SPACE_TYPE_MAX_ENUM;
static Pose g_D;                           // current correction raw -> app
static XrSpace g_measureSpace = XR_NULL_HANDLE; // our own raw space (same type as the app's)
static XrHandTrackerEXT g_hands[2] = { XR_NULL_HANDLE, XR_NULL_HANDLE };
static bool g_handsFailed = false;

// stored references (index 0 = hands, 1 = markers)
struct Reference
{
   bool valid = false;
   Pose A0;          // cabinet pose in app space at reference time
   float width = 0;  // left-right distance at reference time (m)
};
static Reference g_ref[2];
// per marker reference pose (app space), for aligning when only one marker is visible
struct MarkerRef
{
   bool valid = false;
   Pose A;
};
static MarkerRef g_mref[2];
// the real lockbar (learned with the check key held), stored relative to a reference so it follows re-stored references
struct RealLockbar
{
   bool valid = false;
   int src = -1;      // reference it is relative to (0 hands, 1 markers, -1 = absolute app space)
   Pose rel;          // lockbar pose relative to g_ref[src].A0 (origin = top front edge middle, x right, +z towards the player)
   float widthCm = 0;
};
static RealLockbar g_rlb;
static const char* kSourceName[2] = { "hands", "markers" };
static int g_savedSpaceType = -1;

// UI anchor: VPX places its interactive panel (launcher, in-game menu) relative to the head pose it reads with
// xrLocateSpace(VIEW space, reference space) when the panel opens. We answer that call with a stored head pose
// (app space, so it is fixed relative to the cabinet once aligned).
static std::unordered_set<uint64_t> g_appViewSpaces;
static bool g_uiHeadValid = false;
static Pose g_uiHead;
static double g_lastViewLocate = 0;
static XrSpace g_rawViewSpace = XR_NULL_HANDLE;

static Pose Dcopy()
{
   std::lock_guard lock(g_mutex);
   return g_D;
}
static bool IsCorrected(XrSpace s)
{
   std::lock_guard lock(g_mutex);
   return g_corrected.count((uint64_t)s) != 0;
}

// VPX's own room placement (global, changed by its recenter). The reference is only valid for the room
// placement it was stored with.
// VPX writes it to its ini only on exit, so what is read at load time is what VPX uses in this session.
// Every stored position carries the VPX lockbar pose ("anchor") of the room placement it belongs to. A position
// stored in the running session has none yet (the ini is stale then); it gets it at the next start.
struct Anchor
{
   bool valid = false;
   Pose V;
};
static Anchor g_startAnchor;
struct Stored
{
   bool valid = false;
   Pose A0;
   float width = 0;
   bool mValid[2] = {};
   Pose m[2];
   Anchor anchor;
};
static Stored g_store[2];                     // cabinet position: hands, markers (the last one saved)
static std::map<std::string, Stored> g_tables; // marker position saved while this table was loaded
static std::string g_table;                    // file name of the loaded table (lower case)
// lockbar mode: where a table sits relative to the wireframe (its own model can differ), cm and degrees
struct TableOffset { float right = 0, up = 0, toward = 0, yaw = 0; };
static std::map<std::string, TableOffset> g_tableOff;
static Anchor g_uiAnchorRoom;

// player facing notice, shown even with Debug=0
static std::wstring g_notice;
static COLORREF g_noticeColor = 0;
static double g_noticeUntil = 0;

// ---- Debug panel: events shown in the headset ----
static double Now();
struct DbgLine
{
   std::wstring text;
   COLORREF color;
};
static std::mutex g_dbgMutex;
static std::deque<DbgLine> g_dbgEvents;
static double g_dbgShowUntil = 0;
static const COLORREF kWhite = RGB(235, 235, 235), kGreen = RGB(90, 255, 110), kRed = RGB(255, 90, 80), kYellow = RGB(255, 220, 70),
                      kGrey = RGB(160, 160, 160), kCyan = RGB(110, 220, 255);
static std::wstring Widen(const std::string& s)
{
   std::wstring w;
   for (unsigned char c : s)
      w += (wchar_t)c;
   return w;
}
static void DbgEvent(COLORREF color, const wchar_t* fmt, ...)
{
   wchar_t buf[400];
   va_list ap;
   va_start(ap, fmt);
   vswprintf(buf, 400, fmt, ap);
   va_end(ap);
   std::lock_guard lock(g_dbgMutex);
   g_dbgEvents.push_back({ buf, color });
   while (g_dbgEvents.size() > 6)
      g_dbgEvents.pop_front();
   g_dbgShowUntil = Now() + 12.0;
}

static void Notice(COLORREF color, double seconds, const std::wstring& text);
static void ActivateRefs();
static std::string LastLoadedTable(const std::string& vpxIniPath);
static bool ReadVpxRoom(float out[4])
{
   char path[MAX_PATH * 2];
   if (!ExpandEnvironmentStringsA(g_cfg.vpxIni.c_str(), path, sizeof(path)))
      return false;
   static const char* keys[4] = { "RoomYaw", "RoomOffsetX", "RoomOffsetY", "RoomOffsetZ" };
   for (int i = 0; i < 4; i++)
   {
      char buf[64] = {};
      GetPrivateProfileStringA("PlayerVR", keys[i], "", buf, sizeof(buf), path);
      if (buf[0] == 0)
         return false;
      out[i] = (float)atof(buf);
   }
   return true;
}

static void Notice(COLORREF color, double seconds, const std::wstring& text)
{
   std::lock_guard lock(g_dbgMutex);
   g_notice = text;
   g_noticeColor = color;
   g_noticeUntil = Now() + seconds;
}

// where VPX draws the lockbar for the room placement in its ini (SceneLayout: yaw about up, offsets in cm,
// 5 cm from the playfield end to the lockbar). Per table offsets are intentionally not part of it.
static Anchor ReadRoomAnchor()
{
   Anchor a;
   float r[4];
   if (!ReadVpxRoom(r))
      return a;
   char path[MAX_PATH * 2], b[64] = {};
   if (!ExpandEnvironmentStringsA(g_cfg.vpxIni.c_str(), path, sizeof(path)))
      return a;
   GetPrivateProfileStringA("Player", "LockbarHeight", "85", b, sizeof(b), path);
   const float yaw = r[0] / RAD2DEG, c = std::cos(yaw), sn = std::sin(yaw), ox = r[1], oy = r[2] + 5.f;
   a.valid = true;
   a.V = { yawQuat(yaw), { -(ox * c + oy * sn) / 100.f, (r[3] + (float)atof(b)) / 100.f, (ox * sn - oy * c) / 100.f } };
   return a;
}

// moves a pose stored for one room placement into the current one
static Pose ToCurrentRoom(const Anchor& stored, const Pose& p)
{
   if (!stored.valid || !g_startAnchor.valid)
      return p;
   return compose(compose(g_startAnchor.V, inverse(stored.V)), p);
}

// fills g_ref / g_mref: the position of the loaded table if there is one, else the last saved one
static void ActivateRefs()
{
   for (int src = 0; src < 2; src++)
   {
      const Stored* st = &g_store[src];
      if (src == 1)
         if (const auto it = g_tables.find(g_table); it != g_tables.end() && it->second.valid)
            st = &it->second;
      g_ref[src] = { st->valid, ToCurrentRoom(st->anchor, st->A0), st->width };
      if (src == 1)
         for (int i = 0; i < 2; i++)
            g_mref[i] = { st->valid && st->mValid[i], ToCurrentRoom(st->anchor, st->m[i]) };
   }
}

static void WritePose(FILE* f, const Pose& p) { fprintf(f, " %.6f %.6f %.6f %.6f", quatYaw(p.q), p.p.x, p.p.y, p.p.z); }

static void SaveState()
{
   FILE* f = fopen((g_dir + "CabAlign.dat").c_str(), "w");
   if (!f)
   {
      Log("ERROR: cannot write CabAlign.dat");
      return;
   }
   fprintf(f, "spaceType %d\n", g_appSpaceType == XR_REFERENCE_SPACE_TYPE_MAX_ENUM ? g_savedSpaceType : (int)g_appSpaceType);
   for (int i = 0; i < 2; i++)
      if (g_store[i].valid)
      {
         fprintf(f, "ref %d", i);
         WritePose(f, g_store[i].A0);
         fprintf(f, " %.6f\n", g_store[i].width);
         if (g_store[i].anchor.valid)
         {
            fprintf(f, "anchor %d", i);
            WritePose(f, g_store[i].anchor.V);
            fputc('\n', f);
         }
      }
   fprintf(f, "corr");
   WritePose(f, g_D);
   fputc('\n', f);
   for (int i = 0; i < 2; i++)
      if (g_store[1].mValid[i])
      {
         fprintf(f, "mref %d", i);
         WritePose(f, g_store[1].m[i]);
         fputc('\n', f);
      }
   for (const auto& [name, t] : g_tables)
   {
      fprintf(f, "table %d %d %d %.6f", t.mValid[0] ? 1 : 0, t.mValid[1] ? 1 : 0, t.anchor.valid ? 1 : 0, t.width);
      WritePose(f, t.A0);
      WritePose(f, t.m[0]);
      WritePose(f, t.m[1]);
      WritePose(f, t.anchor.V);
      fprintf(f, " |%s\n", name.c_str());
   }
   if (g_uiHeadValid)
   {
      fprintf(f, "uihead");
      WritePose(f, g_uiHead);
      fputc('\n', f);
      if (g_uiAnchorRoom.valid)
      {
         fprintf(f, "uianchor");
         WritePose(f, g_uiAnchorRoom.V);
         fputc('\n', f);
      }
   }
   for (const auto& [name, o] : g_tableOff)
      if (o.right != 0 || o.up != 0 || o.toward != 0 || o.yaw != 0)
         fprintf(f, "toff %.2f %.2f %.2f %.2f |%s\n", o.right, o.up, o.toward, o.yaw, name.c_str());
   if (g_rlb.valid)
      fprintf(f, "lbreal %d %.6f %.6f %.6f %.6f %.3f\n", g_rlb.src, quatYaw(g_rlb.rel.q), g_rlb.rel.p.x, g_rlb.rel.p.y, g_rlb.rel.p.z, g_rlb.widthCm);
   fclose(f);
}

static void LoadState()
{
   g_startAnchor = ReadRoomAnchor();
   FILE* f = fopen((g_dir + "CabAlign.dat").c_str(), "r");
   if (!f)
      return;
   char line[1024];
   while (fgets(line, sizeof(line), f))
   {
      float a, b, c, d, e;
      float v[17];
      int i, l, r, an;
      auto pose = [](const float* p) { return Pose { yawQuat(p[0]), { p[1], p[2], p[3] } }; };
      if (sscanf(line, "spaceType %d", &i) == 1)
         g_savedSpaceType = i;
      else if (sscanf(line, "ref %d %f %f %f %f %f", &i, &a, &b, &c, &d, &e) == 6 && i >= 0 && i < 2)
      {
         g_store[i].valid = true;
         g_store[i].A0 = { yawQuat(a), { b, c, d } };
         g_store[i].width = e;
      }
      else if (sscanf(line, "anchor %d %f %f %f %f", &i, &a, &b, &c, &d) == 5 && i >= 0 && i < 2)
         g_store[i].anchor = { true, { yawQuat(a), { b, c, d } } };
      else if (sscanf(line, "corr %f %f %f %f", &a, &b, &c, &d) == 4)
         g_D = { yawQuat(a), { b, c, d } };
      else if (sscanf(line, "mref %d %f %f %f %f", &i, &a, &b, &c, &d) == 5 && i >= 0 && i < 2)
      {
         g_store[1].mValid[i] = true;
         g_store[1].m[i] = { yawQuat(a), { b, c, d } };
      }
      else if (sscanf(line, "table %d %d %d %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f %f", &l, &r, &an, &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6],
                  &v[7], &v[8], &v[9], &v[10], &v[11], &v[12], &v[13], &v[14], &v[15], &v[16]) >= 19)
      {
         const char* bar = strchr(line, '|');
         std::string name = bar ? bar + 1 : "";
         while (!name.empty() && (name.back() == '\n' || name.back() == '\r'))
            name.pop_back();
         if (!name.empty())
            g_tables[name] = { true, pose(&v[1]), v[0], { l != 0, r != 0 }, { pose(&v[5]), pose(&v[9]) }, { an != 0, pose(&v[13]) } };
      }
      else if (sscanf(line, "toff %f %f %f %f", &a, &b, &c, &d) == 4)
      {
         const char* bar = strchr(line, '|');
         std::string name = bar ? bar + 1 : "";
         while (!name.empty() && (name.back() == '\n' || name.back() == '\r'))
            name.pop_back();
         if (!name.empty())
            g_tableOff[name] = { a, b, c, d };
      }
      else if (sscanf(line, "uianchor %f %f %f %f", &a, &b, &c, &d) == 4)
         g_uiAnchorRoom = { true, { yawQuat(a), { b, c, d } } };
      else if (sscanf(line, "lbreal %d %f %f %f %f %f", &i, &a, &b, &c, &d, &e) == 6 && i >= -1 && i < 2)
         g_rlb = { true, i, { yawQuat(a), { b, c, d } }, e };
      else if (sscanf(line, "uihead %f %f %f %f", &a, &b, &c, &d) == 4)
      {
         g_uiHead = { yawQuat(a), { b, c, d } };
         g_uiHeadValid = true;
      }
   }
   fclose(f);
   // positions saved in an earlier session: the ini now holds the room placement they belong to
   bool bound = false;
   auto bind = [&](bool valid, Anchor& an)
   {
      if (valid && !an.valid && g_startAnchor.valid)
      {
         an = g_startAnchor;
         bound = true;
      }
   };
   for (auto& st : g_store)
      bind(st.valid, st.anchor);
   for (auto& t : g_tables)
      bind(t.second.valid, t.second.anchor);
   bind(g_uiHeadValid, g_uiAnchorRoom);
   if (bound)
      SaveState();
   ActivateRefs();
   Log("Loaded state: spaceType=%d ref hands=%d markers=%d, table positions=%zu, UI anchor=%d, correction yaw=%.2f deg pos=(%.3f %.3f %.3f)", g_savedSpaceType,
      g_ref[0].valid ? 1 : 0, g_ref[1].valid ? 1 : 0, g_tables.size(), g_uiHeadValid ? 1 : 0, quatYaw(g_D.q) * RAD2DEG, g_D.p.x, g_D.p.y, g_D.p.z);
   if (g_startAnchor.valid && g_store[1].valid)
   {
      const Pose rel = compose(inverse(g_startAnchor.V), g_ref[1].A0);
      Log("Saved position relative to the VPX lockbar: right %.1f cm, up %.1f cm, towards player %.1f cm, yaw %.2f deg", rel.p.x * 100.f, rel.p.y * 100.f,
         rel.p.z * 100.f, quatYaw(rel.q) * RAD2DEG);
   }
}

static bool UseHands() { return g_cfg.mode != Mode::Markers && g_cfg.mode != Mode::Controller; }
static bool UseController() { return g_cfg.mode == Mode::Controller; }
static bool CtWanted() { return g_cfg.controllerTest || UseController(); }
static bool CtLocate(XrTime time, Pose& out);
static void CtSamples(XrTime time, std::vector<Vec3>& left, std::vector<Vec3>& right);
static void CtBuzz(XrSession session);
// last pose seen while the cabinet controller lay still: it is fixed, so that stays right while it sleeps,
// as long as the tracking space did not change (headset taken off, tracking lost)
static Pose g_ctLast;
static double g_ctLastAt = 0, g_trackingResetAt = 0;
static bool UseMarkers() { return g_cfg.mode != Mode::Hands; }

// ---------------------------------------------------------------------------------------------------------------------
// Marker tracking (XR_EXT_spatial_marker_tracking). All functions run on the render thread inside xrEndFrame.

static XrSpatialCapabilityEXT g_markerCap = XR_SPATIAL_CAPABILITY_MAX_ENUM_EXT;
static XrSpatialContextEXT g_spatialContext = XR_NULL_HANDLE;
static XrFutureEXT g_contextFuture = XR_NULL_FUTURE_EXT;
static XrFutureEXT g_snapshotFuture = XR_NULL_FUTURE_EXT;
static bool g_markersFailed = false;
static bool g_markerCapsLogged = false;
static int g_markerSnapshotsLogged = 0;
static int g_markerSizeRejected[2] = {}; // per measurement: detections with an implausible size
static std::vector<float> g_markerYaw[2];   // per measurement: yaw of each accepted marker detection (rad)
// per measurement detection statistics (for the log)
struct MarkerStats
{
   int snaps = 0, untracked = 0, unknown = 0;
   int tracked[2] = {}, wrongSize[2] = {};
   float minSize[2] = { 1e9f, 1e9f }, maxSize[2] = { 0.f, 0.f };
   std::string unknownText;
};
static MarkerStats g_mstats;          // current measurement
static MarkerStats g_liveMStats;      // live view (between measurements), logged every 10 s
static double g_liveMStatsStart = 0;
static bool g_logAllSnapshots = false; // manual measurement: log every snapshot


static bool FutureReady(XrFutureEXT future)
{
   XrFuturePollInfoEXT pi { XR_TYPE_FUTURE_POLL_INFO_EXT };
   pi.future = future;
   XrFuturePollResultEXT pr { XR_TYPE_FUTURE_POLL_RESULT_EXT };
   return XR_SUCCEEDED(next_xrPollFutureEXT(g_instance, &pi, &pr)) && pr.state == XR_FUTURE_STATE_READY_EXT;
}

static const char* CapName(XrSpatialCapabilityEXT c)
{
   switch (c)
   {
   case XR_SPATIAL_CAPABILITY_MARKER_TRACKING_QR_CODE_EXT: return "QR code";
   case XR_SPATIAL_CAPABILITY_MARKER_TRACKING_MICRO_QR_CODE_EXT: return "Micro QR code";
   case XR_SPATIAL_CAPABILITY_MARKER_TRACKING_ARUCO_MARKER_EXT: return "ArUco";
   case XR_SPATIAL_CAPABILITY_MARKER_TRACKING_APRIL_TAG_EXT: return "AprilTag";
   case XR_SPATIAL_CAPABILITY_PLANE_TRACKING_EXT: return "plane tracking";
   case XR_SPATIAL_CAPABILITY_ANCHOR_EXT: return "anchor";
   default: return "other";
   }
}

static void MarkerStartContext(XrSession session)
{
   if (!g_markerExtEnabled || g_markersFailed || g_spatialContext != XR_NULL_HANDLE || g_contextFuture != XR_NULL_FUTURE_EXT)
      return;

   // Which marker capabilities does the runtime offer? (logged once, very useful for diagnosis)
   const XrSpatialCapabilityEXT wanted = g_cfg.markerType == MarkerType::Aruco ? XR_SPATIAL_CAPABILITY_MARKER_TRACKING_ARUCO_MARKER_EXT
      : g_cfg.markerType == MarkerType::AprilTag                              ? XR_SPATIAL_CAPABILITY_MARKER_TRACKING_APRIL_TAG_EXT
                                                                              : XR_SPATIAL_CAPABILITY_MARKER_TRACKING_QR_CODE_EXT;
   uint32_t n = 0;
   std::vector<XrSpatialCapabilityEXT> caps;
   if (XR_SUCCEEDED(next_xrEnumerateSpatialCapabilitiesEXT(g_instance, g_systemId, 0, &n, nullptr)) && n > 0)
   {
      caps.resize(n);
      next_xrEnumerateSpatialCapabilitiesEXT(g_instance, g_systemId, n, &n, caps.data());
   }
   bool supported = false, fixedSize = false, staticOpt = false;
   std::string list;
   for (auto c : caps)
   {
      list += std::string(list.empty() ? "" : ", ") + CapName(c) + " (" + std::to_string((int)c) + ")";
      supported |= c == wanted;
   }
   if (supported)
   {
      uint32_t nf = 0;
      std::vector<XrSpatialCapabilityFeatureEXT> feats;
      if (XR_SUCCEEDED(next_xrEnumerateSpatialCapabilityFeaturesEXT(g_instance, g_systemId, wanted, 0, &nf, nullptr)) && nf > 0)
      {
         feats.resize(nf);
         next_xrEnumerateSpatialCapabilityFeaturesEXT(g_instance, g_systemId, wanted, nf, &nf, feats.data());
      }
      for (auto f : feats)
      {
         fixedSize |= f == XR_SPATIAL_CAPABILITY_FEATURE_MARKER_TRACKING_FIXED_SIZE_MARKERS_EXT;
         staticOpt |= f == XR_SPATIAL_CAPABILITY_FEATURE_MARKER_TRACKING_STATIC_MARKERS_EXT;
      }
   }
   if (!g_markerCapsLogged)
   {
      g_markerCapsLogged = true;
      Log("Spatial capabilities of the runtime: %s", list.empty() ? "(none)" : list.c_str());
      Log("Marker type %s: %s (fixed size feature %d, static feature %d)", CapName(wanted), supported ? "SUPPORTED" : "NOT SUPPORTED", fixedSize ? 1 : 0,
         staticOpt ? 1 : 0);
   }
   if (!supported)
   {
      g_markersFailed = true;
      return;
   }
   g_markerCap = wanted;

   static const XrSpatialComponentTypeEXT comps[] = { XR_SPATIAL_COMPONENT_TYPE_MARKER_EXT, XR_SPATIAL_COMPONENT_TYPE_BOUNDED_2D_EXT };
   XrSpatialMarkerStaticOptimizationEXT staticInfo { XR_TYPE_SPATIAL_MARKER_STATIC_OPTIMIZATION_EXT };
   staticInfo.optimizeForStaticMarker = XR_TRUE;
   XrSpatialMarkerSizeEXT sizeInfo { XR_TYPE_SPATIAL_MARKER_SIZE_EXT };
   sizeInfo.markerSideLength = g_cfg.markerSizeCm / 100.f;
   const void* chain = nullptr;
   if (staticOpt)
   {
      staticInfo.next = chain;
      chain = &staticInfo;
   }
   if (fixedSize && g_cfg.markerSizeCm > 0.f)
   {
      sizeInfo.next = chain;
      chain = &sizeInfo;
   }

   // All marker configuration structs share the same layout up to enabledComponents
   XrSpatialCapabilityConfigurationArucoMarkerEXT aruco { XR_TYPE_SPATIAL_CAPABILITY_CONFIGURATION_ARUCO_MARKER_EXT };
   XrSpatialCapabilityConfigurationAprilTagEXT april { XR_TYPE_SPATIAL_CAPABILITY_CONFIGURATION_APRIL_TAG_EXT };
   XrSpatialCapabilityConfigurationQrCodeEXT qr { XR_TYPE_SPATIAL_CAPABILITY_CONFIGURATION_QR_CODE_EXT };
   const XrSpatialCapabilityConfigurationBaseHeaderEXT* cfg;
   if (wanted == XR_SPATIAL_CAPABILITY_MARKER_TRACKING_ARUCO_MARKER_EXT)
   {
      aruco = { XR_TYPE_SPATIAL_CAPABILITY_CONFIGURATION_ARUCO_MARKER_EXT, chain, wanted, 2, comps, (XrSpatialMarkerArucoDictEXT)g_cfg.arucoDict };
      cfg = (const XrSpatialCapabilityConfigurationBaseHeaderEXT*)&aruco;
   }
   else if (wanted == XR_SPATIAL_CAPABILITY_MARKER_TRACKING_APRIL_TAG_EXT)
   {
      april = { XR_TYPE_SPATIAL_CAPABILITY_CONFIGURATION_APRIL_TAG_EXT, chain, wanted, 2, comps, (XrSpatialMarkerAprilTagDictEXT)g_cfg.aprilDict };
      cfg = (const XrSpatialCapabilityConfigurationBaseHeaderEXT*)&april;
   }
   else
   {
      qr = { XR_TYPE_SPATIAL_CAPABILITY_CONFIGURATION_QR_CODE_EXT, chain, wanted, 2, comps };
      cfg = (const XrSpatialCapabilityConfigurationBaseHeaderEXT*)&qr;
   }
   XrSpatialContextCreateInfoEXT ci { XR_TYPE_SPATIAL_CONTEXT_CREATE_INFO_EXT };
   ci.capabilityConfigCount = 1;
   ci.capabilityConfigs = &cfg;
   const XrResult r = next_xrCreateSpatialContextAsyncEXT(session, &ci, &g_contextFuture);
   if (XR_FAILED(r))
   {
      Log("ERROR: xrCreateSpatialContextAsyncEXT failed (%d) - marker tracking disabled", (int)r);
      g_markersFailed = true;
      g_contextFuture = XR_NULL_FUTURE_EXT;
   }
}

static void MarkerDestroy()
{
   if (g_spatialContext != XR_NULL_HANDLE && next_xrDestroySpatialContextEXT)
      next_xrDestroySpatialContextEXT(g_spatialContext);
   g_spatialContext = XR_NULL_HANDLE;
   g_contextFuture = XR_NULL_FUTURE_EXT;
   g_snapshotFuture = XR_NULL_FUTURE_EXT;
   g_markersFailed = false;
}

// Drives the async context / snapshot creation. When 'wantSamples' and a snapshot completes, the
// positions of the left/right markers are appended to the given vectors.
// live marker / hand state for the debug panel
struct LiveSeen
{
   double time = -100;
   float sizeCm = 0;
   bool sizeOk = true;
};
static LiveSeen g_liveMarker[2], g_liveHand[2];
static double g_lastSnapshotDone = -100;

static void MarkerPump(XrSession session, XrTime time, bool wantSamples, bool wantLive, std::vector<Vec3>& outL, std::vector<Vec3>& outR)
{
   if (!g_markerExtEnabled || g_markersFailed)
      return;
   if (g_spatialContext == XR_NULL_HANDLE)
   {
      if (g_contextFuture == XR_NULL_FUTURE_EXT)
         MarkerStartContext(session);
      if (g_contextFuture != XR_NULL_FUTURE_EXT && FutureReady(g_contextFuture))
      {
         XrCreateSpatialContextCompletionEXT done { XR_TYPE_CREATE_SPATIAL_CONTEXT_COMPLETION_EXT };
         const XrResult r = next_xrCreateSpatialContextCompleteEXT(session, g_contextFuture, &done);
         g_contextFuture = XR_NULL_FUTURE_EXT;
         if (XR_FAILED(r) || XR_FAILED(done.futureResult))
         {
            Log("ERROR: spatial context creation failed (%d / %d) - marker tracking disabled", (int)r, (int)done.futureResult);
            g_markersFailed = true;
            return;
         }
         g_spatialContext = done.spatialContext;
         Log("Marker tracking context ready (%s)", CapName(g_markerCap));
      }
      return;
   }
   if ((!wantSamples && !wantLive) || g_measureSpace == XR_NULL_HANDLE)
      return;
   if (!wantSamples && g_snapshotFuture == XR_NULL_FUTURE_EXT && Now() - g_lastSnapshotDone < 0.3)
      return; // live view only: a few snapshots per second are enough

   static const XrSpatialComponentTypeEXT comps[] = { XR_SPATIAL_COMPONENT_TYPE_MARKER_EXT, XR_SPATIAL_COMPONENT_TYPE_BOUNDED_2D_EXT };
   if (g_snapshotFuture == XR_NULL_FUTURE_EXT)
   {
      XrSpatialDiscoverySnapshotCreateInfoEXT ci { XR_TYPE_SPATIAL_DISCOVERY_SNAPSHOT_CREATE_INFO_EXT };
      ci.componentTypeCount = 2;
      ci.componentTypes = comps;
      const XrResult r = next_xrCreateSpatialDiscoverySnapshotAsyncEXT(g_spatialContext, &ci, &g_snapshotFuture);
      if (XR_FAILED(r))
      {
         Log("ERROR: xrCreateSpatialDiscoverySnapshotAsyncEXT failed (%d)", (int)r);
         g_snapshotFuture = XR_NULL_FUTURE_EXT;
         g_markersFailed = true;
      }
      return;
   }
   if (!FutureReady(g_snapshotFuture))
      return;

   XrCreateSpatialDiscoverySnapshotCompletionInfoEXT info { XR_TYPE_CREATE_SPATIAL_DISCOVERY_SNAPSHOT_COMPLETION_INFO_EXT };
   info.baseSpace = g_measureSpace;
   info.time = time;
   info.future = g_snapshotFuture;
   XrCreateSpatialDiscoverySnapshotCompletionEXT done { XR_TYPE_CREATE_SPATIAL_DISCOVERY_SNAPSHOT_COMPLETION_EXT };
   XrResult r = next_xrCreateSpatialDiscoverySnapshotCompleteEXT(g_spatialContext, &info, &done);
   g_snapshotFuture = XR_NULL_FUTURE_EXT;
   g_lastSnapshotDone = Now();
   if (XR_FAILED(r) || XR_FAILED(done.futureResult) || done.snapshot == XR_NULL_HANDLE)
   {
      Log("Marker snapshot failed (%d / %d)", (int)r, (int)done.futureResult);
      return;
   }

   XrSpatialComponentDataQueryConditionEXT cond { XR_TYPE_SPATIAL_COMPONENT_DATA_QUERY_CONDITION_EXT };
   cond.componentTypeCount = 2;
   cond.componentTypes = comps;
   XrSpatialComponentDataQueryResultEXT res { XR_TYPE_SPATIAL_COMPONENT_DATA_QUERY_RESULT_EXT };
   r = next_xrQuerySpatialComponentDataEXT(done.snapshot, &cond, &res);
   const uint32_t n = res.entityIdCountOutput;
   if (XR_SUCCEEDED(r) && n > 0)
   {
      std::vector<XrSpatialEntityIdEXT> ids(n);
      std::vector<XrSpatialEntityTrackingStateEXT> states(n);
      std::vector<XrSpatialMarkerDataEXT> markers(n);
      std::vector<XrSpatialBounded2DDataEXT> bounds(n);
      XrSpatialComponentBounded2DListEXT boundList { XR_TYPE_SPATIAL_COMPONENT_BOUNDED_2D_LIST_EXT };
      boundList.boundCount = n;
      boundList.bounds = bounds.data();
      XrSpatialComponentMarkerListEXT markerList { XR_TYPE_SPATIAL_COMPONENT_MARKER_LIST_EXT };
      markerList.next = &boundList;
      markerList.markerCount = n;
      markerList.markers = markers.data();
      res = { XR_TYPE_SPATIAL_COMPONENT_DATA_QUERY_RESULT_EXT };
      res.next = &markerList;
      res.entityIdCapacityInput = n;
      res.entityIds = ids.data();
      res.entityStateCapacityInput = n;
      res.entityStates = states.data();
      r = next_xrQuerySpatialComponentDataEXT(done.snapshot, &cond, &res);
      MarkerStats& st = wantSamples ? g_mstats : g_liveMStats;
      if (XR_SUCCEEDED(r))
         st.snaps++;
      if (XR_SUCCEEDED(r))
      {
         std::string seen;
         for (uint32_t i = 0; i < res.entityIdCountOutput && i < n; i++)
         {
            int side = -1;
            std::string label;
            if (g_markerCap == XR_SPATIAL_CAPABILITY_MARKER_TRACKING_QR_CODE_EXT)
            {
               char text[256] = {};
               uint32_t len = 0;
               if (markers[i].data.bufferId != XR_NULL_SPATIAL_BUFFER_ID_EXT)
               {
                  XrSpatialBufferGetInfoEXT gi { XR_TYPE_SPATIAL_BUFFER_GET_INFO_EXT };
                  gi.bufferId = markers[i].data.bufferId;
                  next_xrGetSpatialBufferStringEXT(done.snapshot, &gi, sizeof(text) - 1, &len, text);
               }
               label = std::string("'") + text + "'";
               side = g_cfg.leftText == text ? 0 : g_cfg.rightText == text ? 1 : -1;
            }
            else
            {
               label = "id " + std::to_string(markers[i].markerId);
               side = (int)markers[i].markerId == g_cfg.leftId ? 0 : (int)markers[i].markerId == g_cfg.rightId ? 1 : -1;
            }
            const bool tracking = states[i] == XR_SPATIAL_ENTITY_TRACKING_STATE_TRACKING_EXT;
            // the runtime estimates the size itself; a wrong size means a wrong distance -> drop such detections
            const float expected = g_cfg.markerSizeCm / 100.f;
            const float w = bounds[i].extents.width, hgt = bounds[i].extents.height;
            const bool sizeOk = expected <= 0.f || (w > expected * 0.8f && w < expected * 1.25f && hgt > expected * 0.8f && hgt < expected * 1.25f);
            char buf[320];
            {
               if (!tracking)
                  st.untracked++;
               else if (side < 0)
               {
                  st.unknown++;
                  st.unknownText = label;
               }
               else
               {
                  st.tracked[side]++;
                  if (!sizeOk)
                     st.wrongSize[side]++;
                  st.minSize[side] = std::min(st.minSize[side], w * 100.f);
                  st.maxSize[side] = std::max(st.maxSize[side], w * 100.f);
               }
            }
            if (!tracking)
            {
               snprintf(buf, sizeof(buf), "%s%s[not tracking]", seen.empty() ? "" : "; ", label.c_str());
               seen += buf;
               continue;
            }
            {
               // viewing angle: between the marker normal and the direction to the head
               float viewDeg = -1.f;
               XrSpaceLocation hl { XR_TYPE_SPACE_LOCATION };
               if (g_rawViewSpace != XR_NULL_HANDLE && XR_SUCCEEDED(next_xrLocateSpace(g_rawViewSpace, g_measureSpace, time, &hl))
                  && (hl.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT))
               {
                  const Pose mp = fromXr(bounds[i].center);
                  const Vec3 n = qrot(mp.q, { 0, 0, 1 });
                  Vec3 toHead = sub(fromXr(hl.pose).p, mp.p);
                  const float l = len(toHead);
                  if (l > 0.01f)
                     viewDeg = std::acos(std::clamp((n.x * toHead.x + n.y * toHead.y + n.z * toHead.z) / l, -1.f, 1.f)) * RAD2DEG;
               }
               snprintf(buf, sizeof(buf), "%s%s[tracking%s] at (%.3f %.3f %.3f) size %.1fx%.1f cm, view angle %.0f deg, dist %.2f m", seen.empty() ? "" : "; ",
                  label.c_str(), sizeOk ? "" : ", WRONG SIZE - ignored", bounds[i].center.position.x, bounds[i].center.position.y,
                  bounds[i].center.position.z, bounds[i].extents.width * 100.f, bounds[i].extents.height * 100.f, viewDeg,
                  len(sub(fromXr(hl.pose).p, fromXr(bounds[i].center).p)));
            }
            seen += buf;
            if (side >= 0 && tracking && !sizeOk)
               g_markerSizeRejected[side]++;
            if (side >= 0 && tracking)
               g_liveMarker[side] = { Now(), w * 100.f, sizeOk };
            if (side >= 0 && tracking && sizeOk && wantSamples)
            {
               const Vec3 xAxis = qrot(fromXr(bounds[i].center).q, { 1, 0, 0 });
               g_markerYaw[side].push_back(std::atan2(-xAxis.z, xAxis.x));
            }
            if (side >= 0 && tracking && sizeOk && wantSamples)
               (side == 0 ? outL : outR).push_back({ bounds[i].center.position.x, bounds[i].center.position.y, bounds[i].center.position.z });
         }
         if ((g_markerSnapshotsLogged < 3 || g_logAllSnapshots) && wantSamples)
         {
            g_markerSnapshotsLogged++;
            Log("Markers seen: %s", seen.empty() ? "(none)" : seen.c_str());
         }
      }
   }
   else if (g_markerSnapshotsLogged < 3)
   {
      g_markerSnapshotsLogged++;
      Log("Markers seen: (none)%s", XR_FAILED(r) ? " - query failed" : "");
   }
   next_xrDestroySpatialSnapshotEXT(done.snapshot);
}

// ---------------------------------------------------------------------------------------------------------------------
// Input + measurement state machine (runs on the render thread inside xrEndFrame)

enum class Phase { Idle, Settle, Sample };
static Phase g_phase = Phase::Idle;
static bool g_phaseIsReference = false;
static bool g_phaseIsAuto = false;
static double g_phaseStart = 0;
// per measurement: [hand][0 calls, 1 locate failed, 2 hand not active, 3 fingertip not tracked]
static int g_handStats[2][4] = {};
static XrResult g_handLastErr = XR_SUCCESS;

static std::vector<Vec3> g_samples[2][2]; // [source][left/right]
static bool g_btnDown = false;
static double g_btnDownTime = 0;
static bool g_longFired = false;
static int g_joyPollCounter = 0;
static bool g_joyLast = false;
static double g_sessionStart = 0;
static bool g_autoDone = false;
static bool g_sessionAligned = false;
static double g_autoNextTry = 0;
// headset taken off / put back on
static std::atomic<bool> g_resumeRequest { false }; // set by events, handled on the render thread
static std::atomic<bool> g_headsetAway { false };   // runtime says: not worn / not focused
static bool g_wasFocused = false;
static bool g_autoUnlimited = false;                // after putting it on: retry until the codes are seen
static int g_autoFails = 0;
static bool g_singleDone = false;
static bool g_autoCandValid = false;                // automatic align needs two measurements that agree
static Pose g_autoCand;                             // raw cabinet pose of the first one
static double g_lastTick = 0, g_lastHeadCheck = 0, g_headLostSince = 0;

static double Now()
{
   using namespace std::chrono;
   return duration<double>(steady_clock::now().time_since_epoch()).count();
}

static bool g_alignRequest = false;
static bool ButtonPressed()
{
   bool down = false;
   if (g_cfg.key > 0)
      down |= (GetAsyncKeyState(g_cfg.key) & 0x8000) != 0;
   static bool alignWasDown = false;
   const bool alignDown = g_cfg.alignKey > 0 && (GetAsyncKeyState(g_cfg.alignKey) & 0x8000) != 0;
   if (alignDown && !alignWasDown)
      g_alignRequest = true;
   alignWasDown = alignDown;
   if (g_cfg.joyId >= 0 && g_cfg.joyButton > 0)
   {
      if (++g_joyPollCounter >= 3)
      {
         g_joyPollCounter = 0;
         JOYINFOEX ji = {};
         ji.dwSize = sizeof(ji);
         ji.dwFlags = JOY_RETURNBUTTONS;
         g_joyLast = joyGetPosEx((UINT)g_cfg.joyId, &ji) == JOYERR_NOERROR && (ji.dwButtons & (1u << (g_cfg.joyButton - 1)));
      }
      down |= g_joyLast;
   }
   return down;
}

static void StartMeasurement(bool reference, bool automatic, bool noSettle = false)
{
   g_phase = (automatic || noSettle) ? Phase::Sample : Phase::Settle;
   g_phaseIsReference = reference;
   g_phaseIsAuto = automatic;
   g_phaseStart = Now();
   for (auto& s : g_samples)
      for (auto& v : s)
         v.clear();
   memset(g_handStats, 0, sizeof(g_handStats));
   memset(g_markerSizeRejected, 0, sizeof(g_markerSizeRejected));
   g_markerYaw[0].clear();
   g_markerYaw[1].clear();
   g_mstats = MarkerStats {};
   g_logAllSnapshots = !automatic;
   if (!automatic && UseMarkers() && g_spatialContext != XR_NULL_HANDLE)
   {
      // a marker the runtime has lost ('not tracking') often stays lost in that context: start a fresh discovery
      MarkerDestroy();
      Log("Marker tracking context restarted for a fresh detection");
   }
   g_handLastErr = XR_SUCCESS;
   if (!automatic)
   {
      Log("Measurement started (%s)", reference ? "REFERENCE" : "align");
      DbgEvent(kCyan, reference ? L"Referenz-Messung l\u00e4uft - still halten" : L"Ausrichten l\u00e4uft - still halten");
      PlaySoundAsync(Sound::Start);
   }
}

static void EnsureMeasureSpace(XrSession session)
{
   if (g_measureSpace == XR_NULL_HANDLE && g_appSpaceType != XR_REFERENCE_SPACE_TYPE_MAX_ENUM)
   {
      XrReferenceSpaceCreateInfo ci { XR_TYPE_REFERENCE_SPACE_CREATE_INFO };
      ci.referenceSpaceType = g_appSpaceType;
      ci.poseInReferenceSpace = toXr(Pose {});
      if (XR_FAILED(next_xrCreateReferenceSpace(session, &ci, &g_measureSpace)))
         Log("ERROR: cannot create measurement space");
   }
   if (g_rawViewSpace == XR_NULL_HANDLE && g_measureSpace != XR_NULL_HANDLE)
   {
      XrReferenceSpaceCreateInfo ci { XR_TYPE_REFERENCE_SPACE_CREATE_INFO };
      ci.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
      ci.poseInReferenceSpace = toXr(Pose {});
      if (XR_FAILED(next_xrCreateReferenceSpace(session, &ci, &g_rawViewSpace)))
         Log("ERROR: cannot create view space");
   }
}

// UI key: short press = store the current head pose as the UI viewpoint, long press = forget it
static bool g_uiBtnDown = false;
static double g_uiBtnDownTime = 0;
static bool g_uiLongFired = false;

static void StoreUiViewpoint(XrTime time)
{
   XrSpaceLocation loc { XR_TYPE_SPACE_LOCATION };
   const XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
   if (g_rawViewSpace == XR_NULL_HANDLE || XR_FAILED(next_xrLocateSpace(g_rawViewSpace, g_measureSpace, time, &loc)) || (loc.locationFlags & need) != need)
   {
      Log("FAILED: head pose not available for the UI viewpoint");
      PlaySoundAsync(Sound::Error);
      return;
   }
   if (!(loc.locationFlags & XR_SPACE_LOCATION_POSITION_TRACKED_BIT))
   {
      Log("FAILED: head position not tracked (headset not worn?) - UI viewpoint not stored");
      DbgEvent(kRed, L"F6: Kopfposition nicht erfasst - Headset aufsetzen und aufs Cabinet schauen");
      PlaySoundAsync(Sound::Error);
      return;
   }
   std::lock_guard lock(g_mutex);
   const Pose head = compose(g_D, fromXr(loc.pose));
   // sanity check: the player must stand at the cabinet (reference = middle between the two marks)
   const int src = g_ref[1].valid ? 1 : g_ref[0].valid ? 0 : -1;
   if (src >= 0)
   {
      const float dx = head.p.x - g_ref[src].A0.p.x, dz = head.p.z - g_ref[src].A0.p.z;
      const float dist = std::sqrt(dx * dx + dz * dz);
      if (dist > 1.5f)
      {
         Log("FAILED: you are %.2f m away from the cabinet - UI viewpoint not stored (stand at the playing position)", dist);
         DbgEvent(kRed, L"F6 abgelehnt: du bist %.1f m vom Cabinet entfernt. An der Spielposition dr\u00fccken.", dist);
         PlaySoundAsync(Sound::Error);
         return;
      }
   }
   // keep yaw only (VPX only uses the head yaw and position for the panel placement)
   const Vec3 fwd = qrot(head.q, { 0, 0, -1 });
   g_uiHead = { yawQuat(std::atan2(-fwd.x, -fwd.z)), head.p };
   g_uiHeadValid = true;
   g_uiAnchorRoom.valid = false;
   SaveState();
   DbgEvent(kGreen, L"Men\u00fc-Standpunkt gespeichert. Men\u00fc einmal schlie\u00dfen und neu \u00f6ffnen.");
   Log("UI viewpoint stored: yaw %.1f deg pos (%.3f %.3f %.3f). Reopen the launcher/menu to see it there.", quatYaw(g_uiHead.q) * RAD2DEG, g_uiHead.p.x,
      g_uiHead.p.y, g_uiHead.p.z);
   PlaySoundAsync(Sound::Reference);
}

static void TickUiKey(XrTime time, double now)
{
   if (g_cfg.uiKey <= 0)
      return;
   const bool down = (GetAsyncKeyState(g_cfg.uiKey) & 0x8000) != 0;
   if (down && !g_uiBtnDown)
   {
      g_uiBtnDown = true;
      g_uiBtnDownTime = now;
      g_uiLongFired = false;
   }
   else if (down && g_uiBtnDown && !g_uiLongFired && now - g_uiBtnDownTime >= g_cfg.longPress)
   {
      g_uiLongFired = true;
      std::lock_guard lock(g_mutex);
      g_uiHeadValid = false;
      SaveState();
      Log("UI viewpoint cleared - the panel follows the head again");
      DbgEvent(kYellow, L"Men\u00fc-Standpunkt gel\u00f6scht - Men\u00fc folgt wieder dem Blick");
      PlaySoundAsync(Sound::Error);
   }
   else if (!down && g_uiBtnDown)
   {
      g_uiBtnDown = false;
      if (!g_uiLongFired)
         StoreUiViewpoint(time);
   }
}

static void EnsureHandTrackers(XrSession session)
{
   if (g_handsFailed || !g_handExtEnabled || g_hands[0] != XR_NULL_HANDLE)
      return;
   for (int h = 0; h < 2; h++)
   {
      XrHandTrackerCreateInfoEXT ci { XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT };
      ci.hand = h == 0 ? XR_HAND_LEFT_EXT : XR_HAND_RIGHT_EXT;
      ci.handJointSet = XR_HAND_JOINT_SET_DEFAULT_EXT;
      const XrResult r = next_xrCreateHandTrackerEXT(session, &ci, &g_hands[h]);
      if (XR_FAILED(r))
      {
         Log("ERROR: xrCreateHandTrackerEXT failed (%d) - hand tracking not available", (int)r);
         g_handsFailed = true;
         return;
      }
   }
   Log("Hand trackers created");
}

static bool LocateIndexTip(int hand, XrTime time, Vec3& out)
{
   g_handStats[hand][0]++;
   XrHandJointLocationEXT joints[XR_HAND_JOINT_COUNT_EXT];
   XrHandJointLocationsEXT locs { XR_TYPE_HAND_JOINT_LOCATIONS_EXT };
   locs.jointCount = XR_HAND_JOINT_COUNT_EXT;
   locs.jointLocations = joints;
   XrHandJointsLocateInfoEXT li { XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT };
   li.baseSpace = g_measureSpace;
   li.time = time;
   const XrResult lr = next_xrLocateHandJointsEXT(g_hands[hand], &li, &locs);
   if (XR_FAILED(lr))
   {
      g_handStats[hand][1]++;
      g_handLastErr = lr;
      return false;
   }
   if (!locs.isActive)
   {
      g_handStats[hand][2]++;
      return false;
   }
   const XrHandJointLocationEXT& j = joints[XR_HAND_JOINT_INDEX_TIP_EXT];
   const XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
   if ((j.locationFlags & need) != need)
   {
      g_handStats[hand][3]++;
      return false;
   }
   out = { j.pose.position.x, j.pose.position.y, j.pose.position.z };
   return true;
}

static bool Average(const std::vector<Vec3>& s, Vec3& mean, float& spread)
{
   if (s.empty())
      return false;
   Vec3 m;
   for (const Vec3& v : s)
      m = add(m, v);
   m = scale(m, 1.f / (float)s.size());
   float var = 0;
   for (const Vec3& v : s)
   {
      const Vec3 d = sub(v, m);
      var += d.x * d.x + d.y * d.y + d.z * d.z;
   }
   mean = m;
   spread = std::sqrt(var / (float)s.size());
   return true;
}

// Evaluates the samples of one source. Returns false with a reason if unusable.
static bool EvaluateSource(int src, Pose& M, float& width, std::string& why)
{
   const size_t minSamples = src == 0 ? 20 : 3;
   const auto& L = g_samples[src][0];
   const auto& R = g_samples[src][1];
   Vec3 l, r;
   float sl = 0, sr = 0;
   char buf[200];
   if (L.size() < minSamples || R.size() < minSamples || !Average(L, l, sl) || !Average(R, r, sr))
   {
      snprintf(buf, sizeof(buf), "%s: not enough samples (left %zu, right %zu)", kSourceName[src], L.size(), R.size());
      why = buf;
      if (src == 0)
      {
         snprintf(buf, sizeof(buf), " [hand diag L/R: calls %d/%d, error %d/%d (last %d), hand inactive %d/%d, fingertip untracked %d/%d]",
            g_handStats[0][0], g_handStats[1][0], g_handStats[0][1], g_handStats[1][1], (int)g_handLastErr, g_handStats[0][2], g_handStats[1][2],
            g_handStats[0][3], g_handStats[1][3]);
         why += buf;
      }
      else if (g_markerSizeRejected[0] + g_markerSizeRejected[1] > 0)
      {
         snprintf(buf, sizeof(buf), " [ignored for wrong size L/R: %d/%d - check MarkerSizeCm]", g_markerSizeRejected[0], g_markerSizeRejected[1]);
         why += buf;
      }
      return false;
   }
   if (sl * 100.f > g_cfg.maxSpreadCm || sr * 100.f > g_cfg.maxSpreadCm)
   {
      snprintf(buf, sizeof(buf), "%s: not steady (jitter left %.2f cm, right %.2f cm, limit %.2f cm)", kSourceName[src], sl * 100.f, sr * 100.f, g_cfg.maxSpreadCm);
      why = buf;
      return false;
   }
   Vec3 axis = sub(r, l);
   axis.y = 0;
   width = len(axis);
   if (width < 0.15f)
   {
      snprintf(buf, sizeof(buf), "%s: left and right only %.1f cm apart", kSourceName[src], width * 100.f);
      why = buf;
      return false;
   }
   M = { yawQuat(std::atan2(-axis.z, axis.x)), scale(add(l, r), 0.5f) };
   snprintf(buf, sizeof(buf), "%s: width %.1f cm, jitter L %.2f / R %.2f cm, %zu/%zu samples", kSourceName[src], width * 100.f, sl * 100.f, sr * 100.f, L.size(), R.size());
   why = buf;
   return true;
}

// Returns true when the measurement is finished (successfully or not)
static float MeanAngle(const std::vector<float>& a)
{
   float sx = 0, sy = 0;
   for (float v : a)
   {
      sx += std::cos(v);
      sy += std::sin(v);
   }
   return std::atan2(sy, sx);
}

// pose of a single marker from the samples of this measurement (raw space)
static bool SingleMarkerPose(int side, Pose& out, float& spread)
{
   if (UseController())
      return false;
   const auto& s = g_samples[1][side];
   Vec3 m;
   if (s.size() < 3 || g_markerYaw[side].size() != s.size() || !Average(s, m, spread))
      return false;
   out = { yawQuat(MeanAngle(g_markerYaw[side])), m };
   return true;
}

static void LogMarkerStats(const MarkerStats& m = g_mstats, const char* what = "  marker detail")
{
   char sz[2][48];
   for (int i = 0; i < 2; i++)
      if (m.tracked[i] > 0)
         snprintf(sz[i], sizeof(sz[i]), ", size %.1f-%.1f cm", m.minSize[i], m.maxSize[i]);
      else
         sz[i][0] = 0;
   Log("%s: %d snapshots; LEFT seen %d (wrong size %d%s); RIGHT seen %d (wrong size %d%s); not tracking %d; other codes %d%s%s", what, m.snaps,
      m.tracked[0], m.wrongSize[0], sz[0], m.tracked[1], m.wrongSize[1], sz[1], m.untracked, m.unknown, m.unknown ? " e.g. " : "",
      m.unknownText.c_str());
}

static bool FitReferenceToLockbar(Pose& A0);
static bool RefFitsSource();
// lockbar mode needs no stored controller position: the first measurement becomes the reference
static bool CanAdoptController() { return UseController() && g_cfg.fitLockbar && g_rlb.valid && (!g_ref[1].valid || !RefFitsSource()); }

static void FinishMeasurement()
{
   g_phase = Phase::Idle;
   g_logAllSnapshots = false;
   Pose M[2];
   float width[2] = {};
   bool ok[2] = {};
   std::string why[2];
   for (int src = 0; src < 2; src++)
      if (src == 0 ? UseHands() : UseMarkers())
         ok[src] = EvaluateSource(src, M[src], width[src], why[src]);

   std::lock_guard lock(g_mutex);
   ActivateRefs();
   if (ok[1] && !g_phaseIsReference && CanAdoptController())
   {
      // keep the wireframe where it is and hang it on the controller as it lies now
      const Pose bar = g_rlb.src < 0 ? g_rlb.rel : compose(g_ref[1].A0, g_rlb.rel);
      const Pose A0 = compose(g_D, M[1]);
      g_rlb.rel = compose(inverse(A0), bar);
      g_rlb.src = 1;
      g_ref[1] = { true, A0, width[1] };
      Stored st;
      st.valid = true;
      st.A0 = A0;
      st.width = width[1];
      st.anchor = g_startAnchor;
      g_store[1] = st;
      for (auto it = g_tables.begin(); it != g_tables.end();)
         it = std::fabs(it->second.width - kCtWidth) > 0.01f ? g_tables.erase(it) : std::next(it);
      g_autoCandValid = false; // the candidate belonged to the old reference
      Log("Controller taken as reference automatically (lockbar mode): pos (%.3f %.3f %.3f) yaw %.2f deg", A0.p.x, A0.p.y, A0.p.z, quatYaw(A0.q) * RAD2DEG);
      SaveState();
   }
   if (UseController() && ok[1] && !g_phaseIsReference && g_ref[1].valid)
   {
      const float expected = compose(inverse(g_D), g_ref[1].A0).p.y;
      if (std::fabs(M[1].p.y - expected) > 0.15f)
      {
         ok[1] = false;
         why[1] += " - controller is not at its stored height, is it in its place?";
      }
   }
   if (UseMarkers() && !g_phaseIsAuto)
      LogMarkerStats();
   // a saved position is used again and again: only accept it from a solid measurement
   if (g_phaseIsReference && ok[1] && (g_samples[1][0].size() < 15 || g_samples[1][1].size() < 15))
   {
      ok[1] = false;
      why[1] += " - too few samples to save, look straight at both codes";
   }
   if (g_phaseIsReference)
   {
      bool any = false;
      for (int src = 0; src < 2; src++)
      {
         if (!why[src].empty())
         {
            Log("  %s", why[src].c_str());
            DbgEvent(ok[src] ? kGrey : kRed, L"  %ls", Widen(why[src]).c_str());
         }
         if (ok[src])
         {
            // the learned lockbar hangs on the reference: keep it where it is when the reference moves to the controller
            const bool keepBar = src == 1 && UseController() && g_rlb.valid && (g_rlb.src < 0 || (g_rlb.src == 1 && g_ref[1].valid));
            const Pose bar = !keepBar ? Pose {} : g_rlb.src < 0 ? g_rlb.rel : compose(g_ref[1].A0, g_rlb.rel);
            g_ref[src] = { true, compose(g_D, M[src]), width[src] };
            if (keepBar)
            {
               g_rlb.rel = compose(inverse(g_ref[1].A0), bar);
               g_rlb.src = 1;
            }
            if (src == 1 && UseController())
               for (auto it = g_tables.begin(); it != g_tables.end();) // positions saved with the markers are useless now
                  it = std::fabs(it->second.width - kCtWidth) > 0.01f ? g_tables.erase(it) : std::next(it);
            any = true;
            if (src == 1)
               for (int side = 0; side < 2; side++)
               {
                  Pose P;
                  float sp;
                  g_mref[side].valid = SingleMarkerPose(side, P, sp);
                  if (g_mref[side].valid)
                     g_mref[side].A = compose(g_D, P);
               }
            DbgEvent(kGreen, L"REFERENZ gespeichert (%ls), Abstand %.1f cm", src == 0 ? L"H\u00e4nde" : UseController() ? L"Controller" : L"Marker", width[src] * 100.f);
            Log("REFERENCE stored for %s: cabinet yaw %.2f deg pos (%.3f %.3f %.3f)", kSourceName[src], quatYaw(g_ref[src].A0.q) * RAD2DEG,
               g_ref[src].A0.p.x, g_ref[src].A0.p.y, g_ref[src].A0.p.z);
         }
      }
      if (any)
      {
         for (int src = 0; src < 2; src++)
            if (ok[src])
            {
               Stored st;
               st.valid = true;
               st.A0 = g_ref[src].A0;
               st.width = g_ref[src].width;
               if (src == 1)
                  for (int i = 0; i < 2; i++)
                  {
                     st.mValid[i] = g_mref[i].valid;
                     st.m[i] = g_mref[i].A;
                  }
               g_store[src] = st;
               if (src == 1 && !g_table.empty())
                  g_tables[g_table] = st;
            }
         if (ok[1] && !ok[0])
            g_store[0].valid = g_ref[0].valid = false; // may belong to another room placement
         g_autoDone = true;
         g_sessionAligned = true;
         Notice(kGreen, 6, L"Position gespeichert. Sie wird ab jetzt automatisch angewendet.");
         if (g_uiHeadValid)
         {
            // the menu viewpoint belongs to the previous cabinet frame
            g_uiHeadValid = false;
            Log("UI viewpoint cleared because a new reference was stored - store it again with the UI key");
            DbgEvent(kYellow, L"Men\u00fc-Standpunkt zur\u00fcckgesetzt (neue Referenz) - an der Spielposition F6 kurz dr\u00fccken");
         }
         SaveState();
         PlaySoundAsync(Sound::Reference);
      }
      else
      {
         Log("FAILED: no reference stored");
         DbgEvent(kRed, L"FEHLER: keine Referenz gespeichert");
         Notice(kRed, 8, L"Position NICHT gespeichert. Beide QR-Codes gerade ansehen und erneut F9 3 Sekunden halten.");
         PlaySoundAsync(Sound::Error);
      }
      return;
   }

   // Align: prefer markers (more precise, no hands needed), then hands
   int use = -1;
   for (int src : { 1, 0 })
   {
      if (!ok[src])
         continue;
      if (!g_ref[src].valid)
      {
         why[src] += " - but no reference stored for it yet";
         continue;
      }
      if (std::fabs(width[src] - g_ref[src].width) * 100.f > g_cfg.maxWidthDiffCm)
      {
         char buf[120];
         snprintf(buf, sizeof(buf), " - distance differs from reference (%.1f cm) - wrong points?", g_ref[src].width * 100.f);
         why[src] += buf;
         continue;
      }
      use = src;
      break;
   }
   Pose Msingle;
   int single = -1;
   // automatic: after a few attempts one code is better than nothing (applied once, keeps looking for both)
   if (use < 0 && UseMarkers() && (!g_phaseIsAuto || (g_autoFails >= 4 && !g_singleDone)))
   {
      // only one marker usable: align with its own position and orientation (yaw less precise than with two)
      size_t best = 0;
      for (int side = 0; side < 2; side++)
      {
         Pose P;
         float sp;
         if (g_mref[side].valid && g_samples[1][side].size() > best && SingleMarkerPose(side, P, sp) && sp * 100.f <= g_cfg.maxSpreadCm)
         {
            best = g_samples[1][side].size();
            single = side;
            Msingle = P;
         }
      }
   }
   if (use < 0 && single >= 0)
   {
      for (int src = 0; src < 2; src++)
         if (!why[src].empty())
            Log("  %s", why[src].c_str());
      const Pose oldD = g_D;
      const Pose before = compose(oldD, Msingle);
      g_D = compose(g_mref[single].A, inverse(Msingle));
      const Pose& after = g_mref[single].A;
      float dyaw = (quatYaw(after.q) - quatYaw(before.q)) * RAD2DEG;
      while (dyaw > 180.f)
         dyaw -= 360.f;
      while (dyaw < -180.f)
         dyaw += 360.f;
      const Vec3 dp = sub(after.p, before.p);
      SaveState();
      Log("ALIGNED using ONE marker (%s, %zu samples): cabinet corrected by yaw %.2f deg, move (%.1f %.1f %.1f) cm - less precise, the other marker was not usable",
         single == 0 ? "left" : "right", g_samples[1][single].size(), dyaw, dp.x * 100.f, dp.y * 100.f, dp.z * 100.f);
      PlaySoundAsync(Sound::Aligned);
      g_sessionAligned = true;
      if (g_phaseIsAuto)
         g_singleDone = true;
      else
         g_autoDone = true;
      Notice(kYellow, 6, L"Nur ein QR-Code erkannt: Tisch ungefähr ausgerichtet. Bitte beide Codes ansehen.");
      DbgEvent(kYellow, L"AUSGERICHTET nur mit %ls QR-Code: Drehung %.2f\u00b0, Versatz %.1f cm (ungenauer)", single == 0 ? L"LINKEM" : L"RECHTEM", dyaw,
         len(dp) * 100.f);
      return;
   }
   if (use < 0)
   {
      if (g_phaseIsAuto)
         return; // silent, retried later
      for (int src = 0; src < 2; src++)
         if (!why[src].empty())
         {
            Log("  %s", why[src].c_str());
            DbgEvent(kRed, L"  %ls", Widen(why[src]).c_str());
         }
      DbgEvent(kRed, L"FEHLER: Ausrichten nicht m\u00f6glich");
      Notice(kRed, 8, g_ref[1].valid ? (UseController() ? L"Ausrichten nicht möglich. Liegt der linke Controller an seinem Platz?"
                                                          : L"Ausrichten nicht möglich. Bitte beide QR-Codes ansehen und F8 drücken.")
                                    : L"Noch keine Position gespeichert. F9 3 Sekunden halten.");
      Log("FAILED: alignment not possible (hold the button %.0f s to store a reference)", g_cfg.longPress);
      PlaySoundAsync(Sound::Error);
      return;
   }
   if (g_phaseIsAuto && use == 1)
   {
      // a single measurement right after start / putting the headset on can be stale: apply only when two agree
      bool agrees = false;
      if (g_autoCandValid)
      {
         const float dyawCand = std::remainder(quatYaw(M[use].q) - quatYaw(g_autoCand.q), 6.2831853f) * RAD2DEG;
         agrees = len(sub(M[use].p, g_autoCand.p)) < 0.02f && std::fabs(dyawCand) < 2.f;
      }
      g_autoCand = M[use];
      g_autoCandValid = true;
      g_autoFails = 0; // the codes are being seen
      if (!agrees)
      {
         g_autoNextTry = Now() + 0.5;
         return;
      }
      g_autoCandValid = false;
      LogMarkerStats(g_mstats, "  marker detail (automatic)");
   }
   const Pose oldD = g_D;
   // lockbar mode: move the reference so that the learned real lockbar lands on the lockbar VPX draws for this table
   bool fitted = false;
   if (use == 1 && UseController() && g_cfg.fitLockbar)
   {
      Pose A0 = g_ref[1].A0;
      fitted = FitReferenceToLockbar(A0);
      if (fitted)
      {
         g_ref[1].A0 = A0;
         g_store[1].A0 = A0;
         g_store[1].anchor = g_startAnchor;
         if (const auto it = g_tables.find(g_table); it != g_tables.end())
         {
            it->second.A0 = A0;
            it->second.anchor = g_startAnchor;
         }
      }
   }
   g_D = compose(g_ref[use].A0, inverse(M[use]));
   if (use == 1)
      for (int side = 0; side < 2; side++)
      {
         // remember each marker on its own (needed to align when only one of them is usable)
         Pose P;
         float sp;
         if (SingleMarkerPose(side, P, sp))
            g_mref[side] = { true, compose(g_D, P) };
      }
   // how far the cabinet (as VPX sees it) moved: before = where the old correction put it, after = reference pose
   const Pose before = compose(oldD, M[use]);
   const Pose& after = g_ref[use].A0;
   float dyaw = (quatYaw(after.q) - quatYaw(before.q)) * RAD2DEG;
   while (dyaw > 180.f)
      dyaw -= 360.f;
   while (dyaw < -180.f)
      dyaw += 360.f;
   const Pose delta { yawQuat(dyaw / RAD2DEG), { after.p.x - before.p.x, after.p.y - before.p.y, after.p.z - before.p.z } };
   SaveState();
   Log("ALIGNED%s using %s: cabinet corrected by yaw %.2f deg, move (%.1f %.1f %.1f) cm; %s", g_phaseIsAuto ? " (automatic)" : "", kSourceName[use],
      dyaw, delta.p.x * 100.f, delta.p.y * 100.f, delta.p.z * 100.f, why[use].c_str());
   PlaySoundAsync(Sound::Aligned);
   g_sessionAligned = true;
   g_autoDone = true;
   Notice(kGreen, 3, fitted ? L"Tisch an der Lockbar ausgerichtet." : L"Tisch ausgerichtet.");
   DbgEvent(kGreen, L"AUSGERICHTET%ls mit %ls: Drehung %.2f\u00b0, Versatz %.1f cm", g_phaseIsAuto ? L" (automatisch)" : L"", use == 0 ? L"H\u00e4nden" : L"Markern",
      dyaw, std::sqrt(delta.p.x * delta.p.x + delta.p.y * delta.p.y + delta.p.z * delta.p.z) * 100.f);
}

// ---- Hand gesture: both index fingers pointing and resting still on the lockbar ----
static bool g_gestActive = false;
static double g_gestStart = 0, g_gestLastTick = 0;
static int g_gestStage = 0; // 0 nothing fired, 1 align started, 2 reference started
static std::deque<std::pair<double, Vec3>> g_gestHist[2];
static float g_gestWidth = 0;

static bool LocateHandPose(int h, XrTime time, Vec3& tip, bool& pointing)
{
   XrHandJointLocationEXT joints[XR_HAND_JOINT_COUNT_EXT];
   XrHandJointLocationsEXT locs { XR_TYPE_HAND_JOINT_LOCATIONS_EXT };
   locs.jointCount = XR_HAND_JOINT_COUNT_EXT;
   locs.jointLocations = joints;
   XrHandJointsLocateInfoEXT li { XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT };
   li.baseSpace = g_measureSpace;
   li.time = time;
   if (XR_FAILED(next_xrLocateHandJointsEXT(g_hands[h], &li, &locs)) || !locs.isActive)
      return false;
   const XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
   auto P = [&](int j, Vec3& v)
   {
      if ((joints[j].locationFlags & need) != need)
         return false;
      v = { joints[j].pose.position.x, joints[j].pose.position.y, joints[j].pose.position.z };
      return true;
   };
   Vec3 palm, it, mt, rt;
   if (!P(XR_HAND_JOINT_PALM_EXT, palm) || !P(XR_HAND_JOINT_INDEX_TIP_EXT, it) || !P(XR_HAND_JOINT_MIDDLE_TIP_EXT, mt) || !P(XR_HAND_JOINT_RING_TIP_EXT, rt))
      return false;
   const float di = len(sub(it, palm)), dm = len(sub(mt, palm)), dr = len(sub(rt, palm));
   pointing = di > 0.07f && dm < 0.7f * di && dr < 0.7f * di;
   tip = it;
   return true;
}

static void GestureReset()
{
   g_gestActive = false;
   g_gestStage = 0;
   g_gestHist[0].clear();
   g_gestHist[1].clear();
}

static void TickGesture(XrSession session, XrTime time, double now)
{
   if (g_cfg.gesture <= 0 || !g_handExtEnabled || g_handsFailed || g_measureSpace == XR_NULL_HANDLE || !UseHands())
      return;
   if (now - g_gestLastTick < 1.0 / 30.0)
      return;
   g_gestLastTick = now;
   if (g_cfg.checkKey > 0 && (GetAsyncKeyState(g_cfg.checkKey) & 0x8000) != 0)
   {
      GestureReset(); // check key held: the fingers are on the lockbar to learn it, not to align
      return;
   }
   EnsureHandTrackers(session);
   if (g_handsFailed || g_hands[0] == XR_NULL_HANDLE)
      return;

   Vec3 tip[2];
   bool ok = true;
   for (int h = 0; h < 2 && ok; h++)
   {
      bool pointing = false;
      ok = LocateHandPose(h, time, tip[h], pointing) && (pointing || !g_cfg.gesturePointing);
   }
   if (ok)
   {
      // both tips at about the same height, a plausible distance apart (and the reference distance, if known)
      Vec3 axis = sub(tip[1], tip[0]);
      const float dy = std::fabs(axis.y);
      axis.y = 0;
      g_gestWidth = len(axis);
      ok = dy < 0.05f && g_gestWidth > 0.25f && g_gestWidth < 1.2f;
      if (ok && g_ref[0].valid)
         ok = std::fabs(g_gestWidth - g_ref[0].width) * 100.f <= std::max(g_cfg.maxWidthDiffCm, 4.f);
   }
   if (!ok)
   {
      if (g_gestActive && g_gestStage == 0)
         DbgEvent(kGrey, L"Handgeste abgebrochen");
      GestureReset();
      return;
   }
   // still for at least 0.5 s?
   for (int h = 0; h < 2; h++)
   {
      g_gestHist[h].push_back({ now, tip[h] });
      while (!g_gestHist[h].empty() && now - g_gestHist[h].front().first > 0.6)
         g_gestHist[h].pop_front();
   }
   if (now - g_gestHist[0].front().first < 0.5)
      return;
   for (int h = 0; h < 2; h++)
      for (auto& e : g_gestHist[h])
         if (len(sub(e.second, tip[h])) > 0.015f)
         {
            if (g_gestActive && g_gestStage == 0)
               DbgEvent(kGrey, L"Handgeste abgebrochen (Finger bewegt)");
            GestureReset();
            return;
         }
   if (!g_gestActive)
   {
      g_gestActive = true;
      g_gestStart = now;
      g_gestStage = 0;
      Log("Hand gesture detected (fingertips %.1f cm apart)", g_gestWidth * 100.f);
      DbgEvent(kCyan, L"Handgeste erkannt - Finger ruhig halten");
   }
   const double el = now - g_gestStart;
   const bool hasRef = g_ref[0].valid || g_ref[1].valid;
   if (g_gestStage == 0 && hasRef && el >= g_cfg.gestureAlign && g_phase == Phase::Idle)
   {
      Log("Hand gesture: align");
      g_gestStage = 1;
      StartMeasurement(false, false, true);
   }
   if (g_cfg.gestureSave && g_gestStage < 2 && el >= g_cfg.gestureReference && g_phase == Phase::Idle)
   {
      Log("Hand gesture: store reference");
      g_gestStage = 2;
      StartMeasurement(true, false, true);
   }
}

static std::wstring GestureStatus()
{
   if (!g_gestActive)
      return L"";
   const double el = Now() - g_gestStart;
   const bool hasRef = g_ref[0].valid || g_ref[1].valid;
   wchar_t b[200];
   if (!g_cfg.gestureSave)
   {
      if (g_gestStage != 0 || !hasRef)
         return L"";
      swprintf(b, 200, L"Handgeste: Ausrichten in %.1f s", std::max(0.0, g_cfg.gestureAlign - el));
   }
   else if (g_gestStage == 0 && hasRef)
      swprintf(b, 200, L"Handgeste: Ausrichten in %.1f s  (bis %.0f s halten = Referenz speichern)", std::max(0.0, g_cfg.gestureAlign - el), g_cfg.gestureReference);
   else if (g_gestStage < 2)
      swprintf(b, 200, L"Handgeste: Referenz speichern in %.1f s - weiter ruhig halten", std::max(0.0, g_cfg.gestureReference - el));
   else
      swprintf(b, 200, L"Handgeste: Referenz wird gespeichert - Finger liegen lassen");
   return b;
}

static bool g_checkOn = false;
static void TickCheckKey(XrSession session, XrTime time, double now);
static std::wstring g_checkStatus, g_learnStatus;
static bool SetupIncomplete() { return !g_ref[0].valid && !g_ref[1].valid; }

static bool NoticeActive()
{
   std::lock_guard lock(g_dbgMutex);
   return Now() < g_noticeUntil;
}

static bool DbgVisible()
{
   if (g_cfg.debug <= 0)
      return false;
   if (g_cfg.debug >= 2 || g_phase != Phase::Idle || SetupIncomplete() || g_gestActive || g_checkOn || !g_learnStatus.empty())
      return true;
   std::lock_guard lock(g_dbgMutex);
   return Now() < g_dbgShowUntil;
}

static double g_lastLiveHands = 0;
static void TickLiveHands(XrSession session, XrTime time, double now)
{
   if (!UseHands() || now - g_lastLiveHands < 0.1 || g_phase == Phase::Sample)
      return;
   g_lastLiveHands = now;
   EnsureHandTrackers(session);
   if (g_handsFailed || !g_handExtEnabled || g_measureSpace == XR_NULL_HANDLE)
      return;
   Vec3 v;
   for (int h = 0; h < 2; h++)
      if (LocateIndexTip(h, time, v))
         g_liveHand[h].time = now;
}

static void RestartAutoAlign(double now)
{
   if (!g_cfg.realignOnResume || !g_cfg.autoAlign || !UseMarkers() || !g_ref[1].valid)
      return;
   Log("Headset put back on: looking for the QR codes again");
   DbgEvent(kCyan, L"Headset wieder auf - bitte beide QR-Codes anschauen");
   if (g_phase != Phase::Idle && g_phaseIsAuto)
      g_phase = Phase::Idle;
   if (g_phase == Phase::Idle)
      MarkerDestroy(); // drop what the runtime still remembers from before
   g_autoDone = false;
   g_autoUnlimited = true;
   g_autoCandValid = false;
   g_autoFails = 0;
   g_singleDone = false;
   g_autoNextTry = now + g_cfg.resumeDelay;
   g_sessionAligned = false;
}

// Fallbacks for runtimes that send no event: frames paused, or head tracking lost and found again
static void DetectResume(XrTime time, double now)
{
   if (g_lastTick > 0 && now - g_lastTick > 3.0)
   {
      Log("Frames paused for %.1f s", now - g_lastTick);
      g_resumeRequest = true;
      g_trackingResetAt = now;
   }
   g_lastTick = now;
   if (now - g_lastHeadCheck < 0.2 || g_rawViewSpace == XR_NULL_HANDLE || g_measureSpace == XR_NULL_HANDLE)
      return;
   g_lastHeadCheck = now;
   XrSpaceLocation hl { XR_TYPE_SPACE_LOCATION };
   const bool tracked = XR_SUCCEEDED(next_xrLocateSpace(g_rawViewSpace, g_measureSpace, time, &hl))
      && (hl.locationFlags & XR_SPACE_LOCATION_POSITION_TRACKED_BIT);
   if (!tracked)
   {
      if (g_headLostSince == 0)
         g_headLostSince = now;
   }
   else
   {
      if (g_headLostSince > 0 && now - g_headLostSince > 1.0)
      {
         Log("Head tracking was lost for %.1f s", now - g_headLostSince);
         g_resumeRequest = true;
         g_trackingResetAt = now;
      }
      g_headLostSince = 0;
   }
}

// which table is loaded, and what the player should know about it
static void TickTable(double now)
{
   static double last = -100;
   static std::string hinted = "?";
   if (now - last < 3.0)
      return;
   last = now;
   char ini[MAX_PATH * 2];
   if (!ExpandEnvironmentStringsA(g_cfg.vpxIni.c_str(), ini, sizeof(ini)))
      return;
   std::string name = LastLoadedTable(ini);
   name = lower(name.substr(name.find_last_of("\\/") + 1));
   if (name.empty())
      return;
   if (name != g_table)
   {
      std::lock_guard lock(g_mutex);
      g_table = name;
      ActivateRefs();
      const bool own = g_tables.count(name) != 0;
      Log("Table '%s': %s", name.c_str(), own ? "own saved position" : (g_ref[1].valid || g_ref[0].valid) ? "no own position, using the last saved one" : "no saved position");
      g_autoDone = false; // apply this table's position
      g_autoCandValid = false;
      g_autoNextTry = 0;
      g_autoUnlimited = true;
   }
   if (hinted != g_table && g_phase == Phase::Idle && now - g_sessionStart > 12.0)
   {
      hinted = g_table;
      if (!g_ref[0].valid && !g_ref[1].valid)
         Notice(kYellow, 60, L"Noch keine Position gespeichert.\nBitte Tisch ausrichten, beide QR-Codes ansehen und F9 3 Sekunden halten.");
      else if (!g_tables.count(g_table) && !(UseController() && g_cfg.fitLockbar))
         Notice(kYellow, 20, L"Für diesen Tisch ist noch keine Position gespeichert, die letzte wird verwendet.\nEmpfehlung: Sitzt der Tisch richtig, F9 3 Sekunden halten.");
   }
}

// a marker position cannot be used with the controller (they are told apart by their width)
static bool RefFitsSource() { return !UseController() || std::fabs(g_ref[1].width - kCtWidth) < 0.01f; }

static void Tick(XrSession session, XrTime displayTime)
{
   const double now = Now();
   EnsureMeasureSpace(session);
   DetectResume(displayTime, now);
   if (g_resumeRequest.exchange(false))
      RestartAutoAlign(now);
   TickTable(now);
   // ask the player to look at the codes while the automatic alignment is waiting for them
   {
      static double waitingSince = 0, lastAsk = 0;
      const bool waiting = g_cfg.autoAlign && UseMarkers() && !g_autoDone && !g_headsetAway && g_ref[1].valid && (RefFitsSource() || CanAdoptController());
      if (!waiting)
         waitingSince = 0;
      else if (waitingSince == 0)
         waitingSince = now;
      else if (now - waitingSince > 6.0 && now - waitingSince < 60.0 && now - lastAsk > 2.0)
      {
         lastAsk = now;
         Notice(kCyan, 2.5, UseController() ? L"Bitte zum Controller am Automaten sehen." : L"Bitte beide QR-Codes am Automaten ansehen.");
      }
   }
   // the stored position is still the one of the QR codes: say so once instead of asking for the controller forever
   {
      static bool told = false;
      if (!told && g_ref[1].valid && !RefFitsSource() && !CanAdoptController() && now - g_sessionStart > 8.0)
      {
         told = true;
         Log("Stored position belongs to the QR codes - store it again for the controller (F9 3 s)");
         Notice(kYellow, 10, L"Noch keine Controller-Position: Tisch von Hand ausrichten, Controller ansehen, F9 3 s halten.");
      }
   }
   if (g_cfg.uiAnchor)
      TickUiKey(displayTime, now);

   // Button: short press = align, long press = store reference
   const bool down = ButtonPressed();
   if (down && !g_btnDown)
   {
      g_btnDown = true;
      g_btnDownTime = now;
      g_longFired = false;
   }
   else if (down && g_btnDown && !g_longFired && now - g_btnDownTime >= g_cfg.longPress)
   {
      g_longFired = true;
      StartMeasurement(true, false);
   }
   else if (!down && g_btnDown)
   {
      g_btnDown = false;
      if (!g_longFired && (g_phase == Phase::Idle || g_phaseIsAuto))
         StartMeasurement(false, false);
   }

   if (g_alignRequest)
   {
      g_alignRequest = false;
      if (g_phase == Phase::Idle || g_phaseIsAuto)
         StartMeasurement(false, false);
   }

   // Automatic alignment with markers at session start
   if (g_phase == Phase::Idle && g_cfg.autoAlign && UseMarkers() && !g_autoDone && !g_headsetAway && g_ref[1].valid && (RefFitsSource() || CanAdoptController()) && (UseController() || g_spatialContext != XR_NULL_HANDLE)
      && (g_autoUnlimited || g_cfg.autoAlignTimeout <= 0 || now - g_sessionStart < g_cfg.autoAlignTimeout) && now >= g_autoNextTry)
   {
      // a code the runtime has lost often stays lost in that context: start a fresh one now and then
      if (++g_autoFails > 5)
      {
         g_autoFails = 0;
         MarkerDestroy();
      }
      else
      {
         g_autoNextTry = now + 3.0;
         StartMeasurement(false, true);
      }
   }

   TickGesture(session, displayTime, now);
   TickCheckKey(session, displayTime, now);
   const bool sampling = g_phase == Phase::Sample;
   if (now - g_liveMStatsStart >= 10.0)
   {
      if (g_liveMStats.snaps > 0)
         LogMarkerStats(g_liveMStats, "live markers (10 s)");
      g_liveMStats = MarkerStats {};
      g_liveMStatsStart = now;
   }
   if (DbgVisible())
      TickLiveHands(session, displayTime, now);
   if (UseController())
   {
      if (sampling)
      {
         const size_t before = g_samples[1][0].size();
         CtSamples(displayTime, g_samples[1][0], g_samples[1][1]);
         // nothing known about the controller: wake it and ask for a tap
         static double lastBuzz = 0;
         if (g_samples[1][0].size() == before && now - lastBuzz > 1.5)
         {
            lastBuzz = now;
            CtBuzz(session);
            if (!g_phaseIsAuto)
               Notice(kYellow, 2, L"Controller schläft: kurz antippen.");
         }
      }
   }
   else if (UseMarkers())
      MarkerPump(session, displayTime, sampling, DbgVisible(), g_samples[1][0], g_samples[1][1]); // also keeps the context alive / creates it early

   if (g_phase == Phase::Idle)
      return;

   if (g_phase == Phase::Settle)
   {
      if (now - g_phaseStart >= g_cfg.settle)
      {
         g_phase = Phase::Sample;
         g_phaseStart = now;
      }
      return;
   }

   if (UseHands() && !g_phaseIsAuto)
   {
      EnsureHandTrackers(session);
      if (!g_handsFailed && g_handExtEnabled && g_measureSpace != XR_NULL_HANDLE)
      {
         Vec3 v;
         if (LocateIndexTip(0, displayTime, v))
            g_samples[0][0].push_back(v);
         if (LocateIndexTip(1, displayTime, v))
            g_samples[0][1].push_back(v);
      }
   }
   const double elapsed = now - g_phaseStart;
   const bool markersPending = UseMarkers() && !g_markersFailed && g_markerExtEnabled && !g_phaseIsAuto
      && (g_samples[1][0].size() < (g_phaseIsReference ? 15u : 3u) || g_samples[1][1].size() < (g_phaseIsReference ? 15u : 3u));
   if (elapsed >= g_cfg.sample && (!markersPending || elapsed >= g_cfg.sample + (UseController() ? 30.0 : 6.0)))
      FinishMeasurement();
}

// ---------------------------------------------------------------------------------------------------------------------
// Debug panel: head locked quad layer with status, setup guide and recent events (D3D11 apps only)

static PFN_xrEnumerateSwapchainFormats next_xrEnumerateSwapchainFormats = nullptr;
static PFN_xrCreateSwapchain next_xrCreateSwapchain = nullptr;
static PFN_xrDestroySwapchain next_xrDestroySwapchain = nullptr;
static PFN_xrEnumerateSwapchainImages next_xrEnumerateSwapchainImages = nullptr;
static PFN_xrAcquireSwapchainImage next_xrAcquireSwapchainImage = nullptr;
static PFN_xrWaitSwapchainImage next_xrWaitSwapchainImage = nullptr;
static PFN_xrReleaseSwapchainImage next_xrReleaseSwapchainImage = nullptr;

static constexpr int kPanelW = 1024, kPanelH = 640;
static const GUID kIID_ID3D11Multithread = { 0x9b7e4e00, 0x342c, 0x4106, { 0xa1, 0x9f, 0x4f, 0x27, 0x04, 0xf6, 0x89, 0xf0 } };
static ID3D11Device* g_d3dDevice = nullptr;
static XrSwapchain g_panelSwapchain = XR_NULL_HANDLE;
static std::vector<XrSwapchainImageD3D11KHR> g_panelImages;
static bool g_panelSwapRB = false, g_panelReady = false, g_panelFailed = false;
static double g_panelLastDraw = 0;
static std::wstring g_panelLastText;
static int g_panelUsedH = kPanelH;
static HDC g_panelDC = nullptr;
static uint32_t* g_panelBits = nullptr;
static HFONT g_fontTitle = nullptr, g_fontText = nullptr;
static std::vector<uint32_t> g_panelPixels;

static void HandVizDestroy();
static void CheckDestroy();
static void PanelDestroy()
{
   HandVizDestroy();
   CheckDestroy();
   if (g_panelSwapchain != XR_NULL_HANDLE && next_xrDestroySwapchain)
      next_xrDestroySwapchain(g_panelSwapchain);
   g_panelSwapchain = XR_NULL_HANDLE;
   g_panelImages.clear();
   g_panelReady = false;
   g_panelFailed = false;
   g_panelLastText.clear();
   if (g_d3dDevice)
   {
      g_d3dDevice->Release();
      g_d3dDevice = nullptr;
   }
}

static bool PanelCreate(XrSession session)
{
   if (g_panelSwapchain != XR_NULL_HANDLE)
      return true;
   if (g_panelFailed || !g_d3dDevice || !next_xrCreateSwapchain || !next_xrEnumerateSwapchainFormats)
      return false;
   g_panelFailed = true; // until everything below worked
   uint32_t n = 0;
   if (XR_FAILED(next_xrEnumerateSwapchainFormats(session, 0, &n, nullptr)) || n == 0)
   {
      Log("Debug panel: cannot enumerate swapchain formats");
      return false;
   }
   std::vector<int64_t> formats(n);
   next_xrEnumerateSwapchainFormats(session, n, &n, formats.data());
   static const int64_t wanted[] = { DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_B8G8R8A8_UNORM };
   int64_t fmt = 0;
   for (int64_t w : wanted)
   {
      for (int64_t f : formats)
         if (f == w)
            fmt = w;
      if (fmt)
         break;
   }
   if (!fmt)
   {
      Log("Debug panel: no suitable swapchain format");
      return false;
   }
   g_panelSwapRB = fmt == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || fmt == DXGI_FORMAT_R8G8B8A8_UNORM;
   XrSwapchainCreateInfo ci { XR_TYPE_SWAPCHAIN_CREATE_INFO };
   ci.usageFlags = XR_SWAPCHAIN_USAGE_SAMPLED_BIT | XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
   ci.format = fmt;
   ci.sampleCount = 1;
   ci.width = kPanelW;
   ci.height = kPanelH;
   ci.faceCount = 1;
   ci.arraySize = 1;
   ci.mipCount = 1;
   XrResult r = next_xrCreateSwapchain(session, &ci, &g_panelSwapchain);
   if (XR_FAILED(r))
   {
      Log("Debug panel: xrCreateSwapchain failed (%d)", (int)r);
      g_panelSwapchain = XR_NULL_HANDLE;
      return false;
   }
   n = 0;
   next_xrEnumerateSwapchainImages(g_panelSwapchain, 0, &n, nullptr);
   g_panelImages.assign(n, XrSwapchainImageD3D11KHR { XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR });
   r = next_xrEnumerateSwapchainImages(g_panelSwapchain, n, &n, (XrSwapchainImageBaseHeader*)g_panelImages.data());
   if (XR_FAILED(r) || n == 0)
   {
      Log("Debug panel: cannot get swapchain images (%d)", (int)r);
      next_xrDestroySwapchain(g_panelSwapchain);
      g_panelSwapchain = XR_NULL_HANDLE;
      return false;
   }
   if (!g_panelDC)
   {
      BITMAPINFO bi = {};
      bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
      bi.bmiHeader.biWidth = kPanelW;
      bi.bmiHeader.biHeight = -kPanelH; // top-down
      bi.bmiHeader.biPlanes = 1;
      bi.bmiHeader.biBitCount = 32;
      bi.bmiHeader.biCompression = BI_RGB;
      g_panelDC = CreateCompatibleDC(nullptr);
      HBITMAP bmp = CreateDIBSection(g_panelDC, &bi, DIB_RGB_COLORS, (void**)&g_panelBits, nullptr, 0);
      SelectObject(g_panelDC, bmp);
      g_fontTitle = CreateFontW(-40, 0, 0, 0, FW_BOLD, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
      g_fontText = CreateFontW(-29, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, L"Segoe UI");
      g_panelPixels.resize((size_t)kPanelW * kPanelH);
   }
   g_panelFailed = !g_panelBits;
   if (!g_panelFailed)
      Log("Debug panel ready (swapchain format %lld, %u images)", (long long)fmt, n);
   return !g_panelFailed;
}

static std::wstring NextStep(bool markersBothSeen)
{
   if (SetupIncomplete())
   {
      if (UseMarkers() && !markersBothSeen)
         return L"1. Tisch in VPX von Hand genau aufs Cabinet setzen.  2. Beide QR-Codes anschauen, bis beide gr\u00fcn sind.  3. F9 3 s halten.";
      return L"Tisch in VPX von Hand genau aufs Cabinet setzen, dann F9 3 s halten - oder beide Zeigefinger 6 s ruhig auf die Lockbar-Punkte legen (Referenz speichern).";
   }
   if (!g_sessionAligned)
   {
      if (UseMarkers() && g_ref[1].valid)
         return L"Beide QR-Codes anschauen - es wird automatisch ausgerichtet (oder F9 kurz dr\u00fccken).";
      return L"Zeigefinger auf die Lockbar-Punkte legen und F9 kurz dr\u00fccken (ausrichten).";
   }
   if (g_cfg.uiAnchor && !g_uiHeadValid)
      return L"Optional: an deiner Spielposition aufs Cabinet schauen und F6 kurz dr\u00fccken (Men\u00fc-Standpunkt).";
   return L"Alles eingerichtet. Diese Tafel abschalten: Debug=0 in CabAlign.ini.";
}

static void PanelBuild(std::vector<DbgLine>& out)
{
   const double now = Now();
   {
      std::lock_guard lock(g_dbgMutex);
      if (now < g_noticeUntil)
         out.push_back({ g_notice, g_noticeColor });
   }
   if (g_cfg.debug <= 0)
      return;
   wchar_t b[400];
   swprintf(b, 400, L"Referenz:  Marker %ls    H\u00e4nde %ls    |    in dieser Sitzung ausgerichtet: %ls", g_ref[1].valid ? L"ja" : L"NEIN",
      g_ref[0].valid ? L"ja" : L"NEIN", g_sessionAligned ? L"ja" : L"nein");
   out.push_back({ b, SetupIncomplete() ? kYellow : kWhite });

   bool bothSeen = false;
   if (UseMarkers())
   {
      if (!g_markerExtEnabled || g_markersFailed)
         out.push_back({ L"QR-Codes: Erkennung nicht verf\u00fcgbar (siehe CabAlign.log)", kRed });
      else if (g_spatialContext == XR_NULL_HANDLE)
         out.push_back({ L"QR-Codes: Erkennung startet ...", kGrey });
      else
      {
         std::wstring t = L"QR-Codes:  ";
         bool ok[2];
         for (int i = 0; i < 2; i++)
         {
            const bool seen = now - g_liveMarker[i].time < 1.0;
            ok[i] = seen && g_liveMarker[i].sizeOk;
            wchar_t m[120];
            if (!seen)
               swprintf(m, 120, L"%ls nicht gesehen", i == 0 ? L"LINKS" : L"RECHTS");
            else
               swprintf(m, 120, L"%ls erkannt (%.1f cm%ls)", i == 0 ? L"LINKS" : L"RECHTS", g_liveMarker[i].sizeCm,
                  g_liveMarker[i].sizeOk ? L"" : L" - Gr\u00f6\u00dfe passt nicht, MarkerSizeCm pr\u00fcfen");
            t += m;
            if (i == 0)
               t += L"     ";
         }
         bothSeen = ok[0] && ok[1];
         out.push_back({ t, bothSeen ? kGreen : (ok[0] || ok[1]) ? kYellow : kRed });
      }
   }
   if (UseHands())
   {
      if (!g_handExtEnabled || g_handsFailed)
         out.push_back({ L"H\u00e4nde: Handtracking nicht verf\u00fcgbar", kGrey });
      else
      {
         const bool l = now - g_liveHand[0].time < 0.5, r = now - g_liveHand[1].time < 0.5;
         swprintf(b, 400, L"H\u00e4nde:  links %ls     rechts %ls%ls", l ? L"erkannt" : L"--", r ? L"erkannt" : L"--",
            (!l && !r) ? L"     (Controller weglegen, H\u00e4nde ins Blickfeld)" : L"");
         out.push_back({ b, (l && r) ? kGreen : (l || r) ? kYellow : kGrey });
      }
   }
   if (!g_learnStatus.empty())
      out.push_back({ g_learnStatus, kCyan });
   if (g_checkOn)
      out.push_back({ g_checkStatus, kYellow });
   if (const std::wstring gs = GestureStatus(); !gs.empty())
      out.push_back({ gs, kCyan });
   if (g_phase != Phase::Idle && !g_phaseIsAuto)
   {
      swprintf(b, 400, L"Messung l\u00e4uft (%ls) ... still halten", g_phaseIsReference ? L"Referenz" : L"Ausrichten");
      out.push_back({ b, kCyan });
   }
   out.push_back({ L"", kWhite });
   out.push_back({ L"N\u00e4chster Schritt:  " + NextStep(bothSeen), kYellow });
   std::lock_guard lock(g_dbgMutex);
   if (!g_dbgEvents.empty())
   {
      out.push_back({ L"", kWhite });
      out.push_back({ L"Letzte Meldungen:", kGrey });
      for (auto it = g_dbgEvents.rbegin(); it != g_dbgEvents.rend(); ++it)
         out.push_back(*it);
   }
}

static void PanelDraw(const std::vector<DbgLine>& lines)
{
   RECT rc { 0, 0, kPanelW, kPanelH };
   FillRect(g_panelDC, &rc, (HBRUSH)GetStockObject(BLACK_BRUSH));
   HBRUSH frame = CreateSolidBrush(RGB(110, 110, 110));
   FrameRect(g_panelDC, &rc, frame);
   DeleteObject(frame);
   SetBkMode(g_panelDC, TRANSPARENT);
   SelectObject(g_panelDC, g_fontTitle);
   SetTextColor(g_panelDC, kCyan);
   TextOutW(g_panelDC, 20, 10, L"CabAlign", 8);
   SelectObject(g_panelDC, g_fontText);
   int y = 64;
   for (const DbgLine& l : lines)
   {
      if (y >= kPanelH - 10)
         break;
      if (l.text.empty())
      {
         y += 12;
         continue;
      }
      RECT r { 20, y, kPanelW - 20, kPanelH - 6 };
      SetTextColor(g_panelDC, l.color);
      const int h = DrawTextW(g_panelDC, l.text.c_str(), -1, &r, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX);
      y += h + 4;
   }
   g_panelUsedH = std::min(kPanelH, y + 12);
   GdiFlush();
   // premultiplied alpha: dark translucent background, opaque text
   for (size_t i = 0; i < g_panelPixels.size(); i++)
   {
      const uint32_t px = g_panelBits[i];
      const uint32_t bl = px & 255, gr = (px >> 8) & 255, rd = (px >> 16) & 255;
      const uint32_t m = std::max(bl, std::max(gr, rd));
      const uint32_t a = 140 + m * 115 / 255;
      g_panelPixels[i] = g_panelSwapRB ? (rd | (gr << 8) | (bl << 16) | (a << 24)) : (bl | (gr << 8) | (rd << 16) | (a << 24));
   }
}

static void PanelUpload()
{
   uint32_t idx = 0;
   XrSwapchainImageAcquireInfo ai { XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO };
   if (XR_FAILED(next_xrAcquireSwapchainImage(g_panelSwapchain, &ai, &idx)) || idx >= g_panelImages.size())
      return;
   XrSwapchainImageWaitInfo wi { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO };
   wi.timeout = XR_INFINITE_DURATION;
   if (XR_SUCCEEDED(next_xrWaitSwapchainImage(g_panelSwapchain, &wi)))
   {
      ID3D11DeviceContext* ctx = nullptr;
      g_d3dDevice->GetImmediateContext(&ctx);
      if (ctx)
      {
         ID3D11Multithread* mt = nullptr;
         ctx->QueryInterface(kIID_ID3D11Multithread, (void**)&mt);
         if (mt)
            mt->Enter();
         ctx->UpdateSubresource(g_panelImages[idx].texture, 0, nullptr, g_panelPixels.data(), kPanelW * 4, 0);
         if (mt)
         {
            mt->Leave();
            mt->Release();
         }
         ctx->Release();
      }
   }
   XrSwapchainImageReleaseInfo ri { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
   next_xrReleaseSwapchainImage(g_panelSwapchain, &ri);
   g_panelReady = true;
}

// returns true when the panel layer should be submitted this frame
static bool PanelTick(XrSession session)
{
   if ((!DbgVisible() && !NoticeActive()) || g_rawViewSpace == XR_NULL_HANDLE || !PanelCreate(session))
      return false;
   const double now = Now();
   if (now - g_panelLastDraw >= 0.2 || !g_panelReady)
   {
      g_panelLastDraw = now;
      std::vector<DbgLine> lines;
      PanelBuild(lines);
      std::wstring all;
      for (auto& l : lines)
         all += l.text + L"|" + std::to_wstring((unsigned)l.color) + L"\n";
      if (all != g_panelLastText || !g_panelReady)
      {
         g_panelLastText = all;
         PanelDraw(lines);
         PanelUpload();
      }
   }
   return g_panelReady;
}

// ---------------------------------------------------------------------------------------------------------------------
// Hand outline: per hand a quad layer at the depth of the hand, facing the eye, with the skeleton projected onto it

static constexpr int kHandTex = 384;             // pixels per hand (texture is 2 x kHandTex wide)
static constexpr float kHandQuad = 0.30f;        // quad size in meters
static XrSwapchain g_handSwapchain = XR_NULL_HANDLE;
static std::vector<XrSwapchainImageD3D11KHR> g_handImages;
static bool g_handSwapRB = false, g_handVizFailed = false;
static HDC g_handDC = nullptr;
static uint32_t* g_handBits = nullptr;
static std::vector<uint32_t> g_handPixels;
static double g_handVizLast = 0;
static bool g_handVizValid[2] = {};
static XrPosef g_handVizPose[2];

static void HandVizDestroy()
{
   if (g_handSwapchain != XR_NULL_HANDLE && next_xrDestroySwapchain)
      next_xrDestroySwapchain(g_handSwapchain);
   g_handSwapchain = XR_NULL_HANDLE;
   g_handImages.clear();
   g_handVizFailed = false;
   g_handVizValid[0] = g_handVizValid[1] = false;
}

static bool HandVizCreate(XrSession session)
{
   if (g_handSwapchain != XR_NULL_HANDLE)
      return true;
   if (g_handVizFailed || !g_d3dDevice || !next_xrCreateSwapchain || !next_xrEnumerateSwapchainFormats)
      return false;
   g_handVizFailed = true;
   uint32_t n = 0;
   if (XR_FAILED(next_xrEnumerateSwapchainFormats(session, 0, &n, nullptr)) || n == 0)
      return false;
   std::vector<int64_t> formats(n);
   next_xrEnumerateSwapchainFormats(session, n, &n, formats.data());
   static const int64_t wanted[] = { DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_B8G8R8A8_UNORM };
   int64_t fmt = 0;
   for (int64_t w : wanted)
   {
      for (int64_t f : formats)
         if (f == w)
            fmt = w;
      if (fmt)
         break;
   }
   if (!fmt)
      return false;
   g_handSwapRB = fmt == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || fmt == DXGI_FORMAT_R8G8B8A8_UNORM;
   XrSwapchainCreateInfo ci { XR_TYPE_SWAPCHAIN_CREATE_INFO };
   ci.usageFlags = XR_SWAPCHAIN_USAGE_SAMPLED_BIT | XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
   ci.format = fmt;
   ci.sampleCount = 1;
   ci.width = 2 * kHandTex;
   ci.height = kHandTex;
   ci.faceCount = 1;
   ci.arraySize = 1;
   ci.mipCount = 1;
   if (XR_FAILED(next_xrCreateSwapchain(session, &ci, &g_handSwapchain)))
   {
      Log("Hand outline: xrCreateSwapchain failed");
      g_handSwapchain = XR_NULL_HANDLE;
      return false;
   }
   n = 0;
   next_xrEnumerateSwapchainImages(g_handSwapchain, 0, &n, nullptr);
   g_handImages.assign(n, XrSwapchainImageD3D11KHR { XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR });
   if (n == 0 || XR_FAILED(next_xrEnumerateSwapchainImages(g_handSwapchain, n, &n, (XrSwapchainImageBaseHeader*)g_handImages.data())))
   {
      next_xrDestroySwapchain(g_handSwapchain);
      g_handSwapchain = XR_NULL_HANDLE;
      return false;
   }
   if (!g_handDC)
   {
      BITMAPINFO bi = {};
      bi.bmiHeader.biSize = sizeof(bi.bmiHeader);
      bi.bmiHeader.biWidth = 2 * kHandTex;
      bi.bmiHeader.biHeight = -kHandTex;
      bi.bmiHeader.biPlanes = 1;
      bi.bmiHeader.biBitCount = 32;
      bi.bmiHeader.biCompression = BI_RGB;
      g_handDC = CreateCompatibleDC(nullptr);
      HBITMAP bmp = CreateDIBSection(g_handDC, &bi, DIB_RGB_COLORS, (void**)&g_handBits, nullptr, 0);
      SelectObject(g_handDC, bmp);
      g_handPixels.resize((size_t)2 * kHandTex * kHandTex);
   }
   g_handVizFailed = !g_handBits;
   if (!g_handVizFailed)
      Log("Hand outline ready");
   return !g_handVizFailed;
}

static Quat QuatFromBasis(Vec3 x, Vec3 y, Vec3 z)
{
   const float tr = x.x + y.y + z.z;
   Quat q;
   if (tr > 0)
   {
      const float s = std::sqrt(tr + 1.f) * 2.f;
      q = { (y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s, 0.25f * s };
   }
   else if (x.x > y.y && x.x > z.z)
   {
      const float s = std::sqrt(1.f + x.x - y.y - z.z) * 2.f;
      q = { 0.25f * s, (y.x + x.y) / s, (z.x + x.z) / s, (y.z - z.y) / s };
   }
   else if (y.y > z.z)
   {
      const float s = std::sqrt(1.f + y.y - x.x - z.z) * 2.f;
      q = { (y.x + x.y) / s, 0.25f * s, (z.y + y.z) / s, (z.x - x.z) / s };
   }
   else
   {
      const float s = std::sqrt(1.f + z.z - x.x - y.y) * 2.f;
      q = { (z.x + x.z) / s, (z.y + y.z) / s, 0.25f * s, (x.y - y.x) / s };
   }
   return q;
}
static Vec3 cross(Vec3 a, Vec3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
static float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

// returns true when at least one hand quad should be submitted this frame
static bool HandVizTick(XrSession session, XrTime time)
{
   g_handVizValid[0] = g_handVizValid[1] = false;
   if (g_cfg.showHands <= 0 || !g_handExtEnabled || g_handsFailed || g_rawViewSpace == XR_NULL_HANDLE)
      return false;
   EnsureHandTrackers(session);
   if (g_handsFailed || g_hands[0] == XR_NULL_HANDLE || !HandVizCreate(session))
      return false;

   XrHandJointLocationEXT joints[2][XR_HAND_JOINT_COUNT_EXT];
   bool active[2] = {}, pointing[2] = {};
   for (int h = 0; h < 2; h++)
   {
      XrHandJointLocationsEXT locs { XR_TYPE_HAND_JOINT_LOCATIONS_EXT };
      locs.jointCount = XR_HAND_JOINT_COUNT_EXT;
      locs.jointLocations = joints[h];
      XrHandJointsLocateInfoEXT li { XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT };
      li.baseSpace = g_rawViewSpace;
      li.time = time;
      active[h] = XR_SUCCEEDED(next_xrLocateHandJointsEXT(g_hands[h], &li, &locs)) && locs.isActive
         && (joints[h][XR_HAND_JOINT_PALM_EXT].locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT);
      if (active[h])
      {
         auto P = [&](int j) { return Vec3 { joints[h][j].pose.position.x, joints[h][j].pose.position.y, joints[h][j].pose.position.z }; };
         const Vec3 palm = P(XR_HAND_JOINT_PALM_EXT);
         const float di = len(sub(P(XR_HAND_JOINT_INDEX_TIP_EXT), palm)), dm = len(sub(P(XR_HAND_JOINT_MIDDLE_TIP_EXT), palm)),
                     dr = len(sub(P(XR_HAND_JOINT_RING_TIP_EXT), palm));
         pointing[h] = di > 0.07f && dm < 0.7f * di && dr < 0.7f * di;
      }
   }
   if (!active[0] && !active[1])
      return false;
   if (g_cfg.showHands == 1 && !DbgVisible() && !pointing[0] && !pointing[1])
      return false;

   const double now = Now();
   const bool redraw = now - g_handVizLast >= 1.0 / 45.0;
   if (redraw)
   {
      RECT rc { 0, 0, 2 * kHandTex, kHandTex };
      FillRect(g_handDC, &rc, (HBRUSH)GetStockObject(BLACK_BRUSH));
   }
   static const int chains[][6] = {
      { XR_HAND_JOINT_WRIST_EXT, 2, 3, 4, 5, -1 },
      { XR_HAND_JOINT_WRIST_EXT, 6, 7, 8, 9, 10 },
      { XR_HAND_JOINT_WRIST_EXT, 11, 12, 13, 14, 15 },
      { XR_HAND_JOINT_WRIST_EXT, 16, 17, 18, 19, 20 },
      { XR_HAND_JOINT_WRIST_EXT, 21, 22, 23, 24, 25 },
      { 3, 7, 12, 17, 22, -1 }, // knuckle line
   };
   const XrSpaceLocationFlags trackedBits = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
   for (int h = 0; h < 2; h++)
   {
      if (!active[h])
         continue;
      auto P = [&](int j) { return Vec3 { joints[h][j].pose.position.x, joints[h][j].pose.position.y, joints[h][j].pose.position.z }; };
      const Vec3 c = P(XR_HAND_JOINT_PALM_EXT);
      const float dist = len(c);
      if (dist < 0.1f)
         continue;
      const Vec3 z = scale(c, -1.f / dist); // towards the eye
      Vec3 x = cross(Vec3 { 0, 1, 0 }, z);
      if (len(x) < 1e-3f)
         x = { 1, 0, 0 };
      x = scale(x, 1.f / len(x));
      const Vec3 y = cross(z, x);
      const Quat q = QuatFromBasis(x, y, z);
      g_handVizPose[h] = { { q.x, q.y, q.z, q.w }, { c.x, c.y, c.z } };
      g_handVizValid[h] = true;
      if (!redraw)
         continue;
      auto toPx = [&](Vec3 p, POINT& o)
      {
         const float dz = dot(p, z);
         if (dz > -0.01f)
            return false;
         const Vec3 pr = scale(p, dot(c, z) / dz); // ray from the eye onto the quad plane
         const Vec3 d = sub(pr, c);
         o.x = h * kHandTex + (LONG)((dot(d, x) / kHandQuad + 0.5f) * kHandTex);
         o.y = (LONG)((0.5f - dot(d, y) / kHandQuad) * kHandTex);
         return true;
      };
      const bool gesture = g_gestActive;
      for (int ci = 0; ci < 6; ci++)
      {
         const bool isIndex = ci == 1;
         for (int k = 0; k < 5 && chains[ci][k + 1] >= 0; k++)
         {
            const int a = chains[ci][k], b = chains[ci][k + 1];
            POINT pa, pb;
            if (!toPx(P(a), pa) || !toPx(P(b), pb))
               continue;
            const bool tracked = (joints[h][a].locationFlags & trackedBits) == trackedBits && (joints[h][b].locationFlags & trackedBits) == trackedBits;
            COLORREF col = tracked ? RGB(150, 200, 255) : RGB(255, 80, 70);
            if (gesture)
               col = RGB(90, 255, 110);
            else if (isIndex && pointing[h] && tracked)
               col = RGB(255, 230, 60);
            HPEN pen = CreatePen(PS_SOLID, isIndex ? 7 : 5, col);
            HGDIOBJ old = SelectObject(g_handDC, pen);
            MoveToEx(g_handDC, pa.x, pa.y, nullptr);
            LineTo(g_handDC, pb.x, pb.y);
            SelectObject(g_handDC, old);
            DeleteObject(pen);
         }
      }
      // index fingertip marker
      POINT t;
      if (toPx(P(XR_HAND_JOINT_INDEX_TIP_EXT), t))
      {
         const bool tr = (joints[h][XR_HAND_JOINT_INDEX_TIP_EXT].locationFlags & trackedBits) == trackedBits;
         const COLORREF col = gesture ? RGB(90, 255, 110) : !tr ? RGB(255, 80, 70) : pointing[h] ? RGB(255, 230, 60) : RGB(255, 255, 255);
         HBRUSH br = CreateSolidBrush(col);
         HGDIOBJ oldB = SelectObject(g_handDC, br);
         HGDIOBJ oldP = SelectObject(g_handDC, GetStockObject(NULL_PEN));
         Ellipse(g_handDC, t.x - 10, t.y - 10, t.x + 11, t.y + 11);
         SelectObject(g_handDC, oldP);
         SelectObject(g_handDC, oldB);
         DeleteObject(br);
      }
   }
   if (!g_handVizValid[0] && !g_handVizValid[1])
      return false;
   if (redraw)
   {
      g_handVizLast = now;
      GdiFlush();
      for (size_t i = 0; i < g_handPixels.size(); i++)
      {
         const uint32_t px = g_handBits[i];
         const uint32_t bl = px & 255, gr = (px >> 8) & 255, rd = (px >> 16) & 255;
         const uint32_t a = std::max(bl, std::max(gr, rd)) * 220 / 255; // black = transparent, lines slightly see-through
         const uint32_t r2 = rd * 220 / 255, g2 = gr * 220 / 255, b2 = bl * 220 / 255;
         g_handPixels[i] = g_handSwapRB ? (r2 | (g2 << 8) | (b2 << 16) | (a << 24)) : (b2 | (g2 << 8) | (r2 << 16) | (a << 24));
      }
      uint32_t idx = 0;
      XrSwapchainImageAcquireInfo ai { XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO };
      if (XR_FAILED(next_xrAcquireSwapchainImage(g_handSwapchain, &ai, &idx)) || idx >= g_handImages.size())
         return false;
      XrSwapchainImageWaitInfo wi { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO };
      wi.timeout = XR_INFINITE_DURATION;
      if (XR_SUCCEEDED(next_xrWaitSwapchainImage(g_handSwapchain, &wi)))
      {
         ID3D11DeviceContext* ctx = nullptr;
         g_d3dDevice->GetImmediateContext(&ctx);
         if (ctx)
         {
            ID3D11Multithread* mt = nullptr;
            ctx->QueryInterface(kIID_ID3D11Multithread, (void**)&mt);
            if (mt)
               mt->Enter();
            ctx->UpdateSubresource(g_handImages[idx].texture, 0, nullptr, g_handPixels.data(), 2 * kHandTex * 4, 0);
            if (mt)
            {
               mt->Leave();
               mt->Release();
            }
            ctx->Release();
         }
      }
      XrSwapchainImageReleaseInfo ri { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
      next_xrReleaseSwapchainImage(g_handSwapchain, &ri);
   }
   return true;
}

// ---------------------------------------------------------------------------------------------------------------------
// Check windows: passthrough patches with a crosshair at the corners / middle of the VIRTUAL lockbar (and on the front),
// so the real cabinet shows through exactly where VPX draws its lockbar.

static bool g_ptExtEnabled = false;
static PFN_xrCreatePassthroughFB pt_xrCreatePassthroughFB = nullptr;
static PFN_xrDestroyPassthroughFB pt_xrDestroyPassthroughFB = nullptr;
static PFN_xrPassthroughStartFB pt_xrPassthroughStartFB = nullptr;
static PFN_xrPassthroughPauseFB pt_xrPassthroughPauseFB = nullptr;
static PFN_xrCreatePassthroughLayerFB pt_xrCreatePassthroughLayerFB = nullptr;
static PFN_xrDestroyPassthroughLayerFB pt_xrDestroyPassthroughLayerFB = nullptr;
static PFN_xrPassthroughLayerResumeFB pt_xrPassthroughLayerResumeFB = nullptr;
static PFN_xrPassthroughLayerPauseFB pt_xrPassthroughLayerPauseFB = nullptr;
static PFN_xrCreateTriangleMeshFB pt_xrCreateTriangleMeshFB = nullptr;
static PFN_xrDestroyTriangleMeshFB pt_xrDestroyTriangleMeshFB = nullptr;
static PFN_xrCreateGeometryInstanceFB pt_xrCreateGeometryInstanceFB = nullptr;
static PFN_xrDestroyGeometryInstanceFB pt_xrDestroyGeometryInstanceFB = nullptr;
static PFN_xrGeometryInstanceSetTransformFB pt_xrGeometryInstanceSetTransformFB = nullptr;

static constexpr int kMaxWindows = 6, kCrossTex = 256;
static constexpr int kMaxGeom = kMaxWindows + 4; // plus one window per cabinet button
static XrPassthroughFB g_pt = XR_NULL_HANDLE;
static XrPassthroughLayerFB g_ptLayer = XR_NULL_HANDLE;
static XrTriangleMeshFB g_ptMesh = XR_NULL_HANDLE;
static XrGeometryInstanceFB g_ptGeom[kMaxGeom] = {};
static bool g_cabShow = false;  // set by CheckTick: draw the wireframe in this frame
static Pose g_cabAnchor;        // lockbar frame in measure space
static float g_cabWidthCm = 0;
static bool g_ptRunning = false, g_ptFailed = false;
static XrSwapchain g_crossSwapchain = XR_NULL_HANDLE;
static bool g_crossReady = false, g_crossFailed = false;
static bool g_checkKeyDown = false;
static double g_checkLastRead = -100;

struct VirtualLockbar
{
   bool valid = false;
   Pose pose;          // app space: origin = lockbar top middle, x = to the right, -z = towards the backbox
   float widthCm = 0;
   float ty = 0, tz = 0; // the table's VPX offsets (cm)
};
static VirtualLockbar g_vlb;

// manual fine tuning (ini / Ctrl keys), in the lockbar frame
static Pose LockbarAdjust()
{
   const float p = g_cfg.lbAdjPitchDeg / RAD2DEG / 2, r = g_cfg.lbAdjRollDeg / RAD2DEG / 2;
   const Quat pitch { std::sin(p), 0, 0, std::cos(p) }, roll { 0, 0, std::sin(r), std::cos(r) };
   return { qmul(yawQuat(g_cfg.lbAdjYawDeg / RAD2DEG), qmul(pitch, roll)), { g_cfg.lbAdjRightCm / 100.f, g_cfg.lbAdjUpCm / 100.f, g_cfg.lbAdjTowardCm / 100.f } };
}

// the learned real lockbar in app space (with the manual fine tuning from the ini)
static bool RealLockbarPose(Pose& out, float& widthCm)
{
   if (!g_rlb.valid)
      return false;
   Pose base {};
   if (g_rlb.src >= 0)
   {
      if (!g_ref[g_rlb.src].valid)
         return false;
      base = g_ref[g_rlb.src].A0;
   }
   out = compose(compose(base, g_rlb.rel), LockbarAdjust());
   widthCm = g_rlb.widthCm;
   return true;
}

static void ComputeVirtualLockbar();

// the table's own offset, or for a table not adjusted yet the typical one (median of the adjusted tables)
static TableOffset TableOffsetFor(const std::string& table, bool* typical = nullptr)
{
   if (typical)
      *typical = false;
   if (const auto it = g_tableOff.find(table); it != g_tableOff.end())
      return it->second;
   if (g_tableOff.size() < 3)
      return {};
   auto median = [&](float TableOffset::*m)
   {
      std::vector<float> v;
      for (const auto& [name, t] : g_tableOff)
         v.push_back(t.*m);
      std::sort(v.begin(), v.end());
      return v.size() % 2 ? v[v.size() / 2] : 0.5f * (v[v.size() / 2 - 1] + v[v.size() / 2]);
   };
   if (typical)
      *typical = true;
   return { median(&TableOffset::right), median(&TableOffset::up), median(&TableOffset::toward), median(&TableOffset::yaw) };
}

// new controller reference pose (app space) that puts the real lockbar onto the VPX lockbar of the loaded table
static bool FitReferenceToLockbar(Pose& A0)
{
   if (!g_rlb.valid || g_rlb.src != 1)
   {
      Log("Lockbar fit skipped: no real lockbar on the controller reference (F7 3 s)");
      return false;
   }
   ComputeVirtualLockbar();
   if (!g_vlb.valid)
   {
      Log("Lockbar fit skipped: VPX lockbar of the table unknown");
      return false;
   }
   const Pose rel = compose(g_rlb.rel, LockbarAdjust());
   const Pose relFlat { yawQuat(quatYaw(rel.q)), rel.p }; // the table stays level: only the yaw of the real lockbar counts
   Pose V { yawQuat(quatYaw(g_vlb.pose.q)), g_vlb.pose.p };
   bool typical = false;
   const TableOffset o = TableOffsetFor(g_table, &typical);
   // the table lockbar sits at "offset" in the frame of the real lockbar: the real lockbar goes to V * inverse(offset)
   const Pose off { yawQuat(o.yaw / RAD2DEG), { o.right / 100.f, o.up / 100.f, o.toward / 100.f } };
   V = compose(V, inverse(off));
   const Pose old = A0;
   A0 = compose(V, inverse(relFlat));
   const float dyaw = std::remainder(quatYaw(A0.q) - quatYaw(old.q), 6.2831853f) * RAD2DEG;
   static int quiet = 0; // not for every key repeat
   if (len(sub(A0.p, old.p)) > 0.005f || std::fabs(dyaw) > 0.3f || quiet++ % 20 == 0)
      Log("Lockbar fit: real lockbar to (%.3f %.3f %.3f) yaw %.2f deg, table width %.1f cm, real %.1f cm, table offset%s right %.1f up %.1f towards player %.1f cm yaw %.1f deg; reference moved by %.1f cm, yaw %.2f deg",
         V.p.x, V.p.y, V.p.z, quatYaw(V.q) * RAD2DEG, g_vlb.widthCm, g_rlb.widthCm, typical ? " (typical)" : "", o.right, o.up, o.toward, o.yaw, len(sub(A0.p, old.p)) * 100.f, dyaw);
   return true;
}

static float ParseF(const char* b) { std::string t(b); for (char& ch : t) if (ch == ',') ch = '.'; return (float)atof(t.c_str()); }

static std::string LastLoadedTable(const std::string& vpxIniPath)
{
   const size_t slash = vpxIniPath.find_last_of("\\/");
   const std::string logPath = (slash == std::string::npos ? std::string() : vpxIniPath.substr(0, slash + 1)) + "vpinball.log";
   HANDLE f = CreateFileA(logPath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
   if (f == INVALID_HANDLE_VALUE)
      return {};
   LARGE_INTEGER size {};
   GetFileSizeEx(f, &size);
   const LONGLONG start = std::max<LONGLONG>(0, size.QuadPart - 2 * 1024 * 1024);
   LARGE_INTEGER pos;
   pos.QuadPart = start;
   SetFilePointerEx(f, pos, nullptr, FILE_BEGIN);
   std::string buf((size_t)(size.QuadPart - start), '\0');
   DWORD got = 0;
   ReadFile(f, buf.data(), (DWORD)buf.size(), &got, nullptr);
   CloseHandle(f);
   buf.resize(got);
   static const char* tag = "LoadGameFromFilename ";
   const size_t at = buf.rfind(tag);
   if (at == std::string::npos)
      return {};
   size_t b = at + strlen(tag), e = buf.find_first_of("\r\n", b);
   return buf.substr(b, e == std::string::npos ? std::string::npos : e - b);
}

// playfield width (VPU) from the table file: GameStg/GameData records LEFT / RGHT
static bool ReadTableWidth(const std::string& vpx, float& widthVpu)
{
   const int wn = MultiByteToWideChar(CP_ACP, 0, vpx.c_str(), -1, nullptr, 0);
   std::wstring w(wn, L'\0');
   MultiByteToWideChar(CP_ACP, 0, vpx.c_str(), -1, w.data(), wn);
   static const IID kIID_IStorage = { 0x0000000b, 0x0000, 0x0000, { 0xc0, 0, 0, 0, 0, 0, 0, 0x46 } };
   IStorage* root = nullptr;
   if (FAILED(StgOpenStorageEx(w.c_str(), STGM_READ | STGM_SHARE_DENY_WRITE, STGFMT_STORAGE, 0, nullptr, nullptr, kIID_IStorage, (void**)&root))
      && FAILED(StgOpenStorageEx(w.c_str(), STGM_READ | STGM_SHARE_DENY_NONE | STGM_TRANSACTED, STGFMT_STORAGE, 0, nullptr, nullptr, kIID_IStorage, (void**)&root)))
      return false;
   bool ok = false;
   IStorage* game = nullptr;
   if (SUCCEEDED(root->OpenStorage(L"GameStg", nullptr, STGM_READ | STGM_SHARE_EXCLUSIVE, nullptr, 0, &game)))
   {
      IStream* st = nullptr;
      if (SUCCEEDED(game->OpenStream(L"GameData", nullptr, STGM_READ | STGM_SHARE_EXCLUSIVE, 0, &st)))
      {
         std::vector<uint8_t> d(64 * 1024);
         ULONG got = 0;
         st->Read(d.data(), (ULONG)d.size(), &got);
         d.resize(got);
         float left = 0, right = 0;
         bool hl = false, hr = false;
         for (size_t pos = 0; pos + 8 <= d.size() && !(hl && hr);)
         {
            int32_t len;
            memcpy(&len, &d[pos], 4);
            const char* tag = (const char*)&d[pos + 4];
            if (len < 4 || memcmp(tag, "CODE", 4) == 0 || memcmp(tag, "ENDB", 4) == 0)
               break;
            if (len == 8 && pos + 12 <= d.size())
            {
               if (memcmp(tag, "LEFT", 4) == 0) { memcpy(&left, &d[pos + 8], 4); hl = true; }
               if (memcmp(tag, "RGHT", 4) == 0) { memcpy(&right, &d[pos + 8], 4); hr = true; }
            }
            pos += 4 + (size_t)len;
         }
         ok = hl && hr && right > left;
         widthVpu = right - left;
         st->Release();
      }
      game->Release();
   }
   root->Release();
   return ok;
}

// Inverse of VPX's controller based table positioning (VRDevice): where VPX draws the lockbar in its (app) stage space
static void ComputeVirtualLockbar()
{
   char iniPath[MAX_PATH * 2];
   if (!ExpandEnvironmentStringsA(g_cfg.vpxIni.c_str(), iniPath, sizeof(iniPath)))
      return;
   const std::string table = LastLoadedTable(iniPath);
   std::string tableIni;
   if (!table.empty())
   {
      const size_t dot = table.find_last_of('.');
      tableIni = (dot == std::string::npos ? table : table.substr(0, dot)) + ".ini";
   }
   auto get = [&](const char* sec, const char* key, float def, bool* fromTable = nullptr)
   {
      char b[64] = {};
      if (!tableIni.empty())
      {
         GetPrivateProfileStringA(sec, key, "", b, sizeof(b), tableIni.c_str());
         if (b[0])
         {
            if (fromTable)
               *fromTable = true;
            return ParseF(b);
         }
      }
      GetPrivateProfileStringA(sec, key, "", b, sizeof(b), iniPath);
      return b[0] ? ParseF(b) : def;
   };
   const float yaw = get("PlayerVR", "RoomYaw", 0.f), ox = get("PlayerVR", "RoomOffsetX", 0.f), oy = get("PlayerVR", "RoomOffsetY", 0.f),
               oz = get("PlayerVR", "RoomOffsetZ", 0.f), ty = get("PlayerVR", "TableOffsetY", 0.f), tz = get("PlayerVR", "TableOffsetZ", 0.f);
   const bool overW = get("PlayerVR", "OverrideLockbarWidth", 1.f) != 0.f, overH = get("PlayerVR", "OverrideLockbarHeight", 1.f) != 0.f;
   const float lockW = get("Player", "LockbarWidth", 70.f), lockH = get("Player", "LockbarHeight", 85.f);

   static std::string s_widthTable;
   static float s_tableWidthCm = 0;
   if (table != s_widthTable)
   {
      s_widthTable = table;
      float wv = 0;
      s_tableWidthCm = (!table.empty() && ReadTableWidth(table, wv)) ? wv * (float)(2.54 * 1.0625 / 50.) + 2.25f * 2.54f : 0.f;
      if (s_tableWidthCm <= 0)
         Log("Check windows: playfield width of '%s' not readable - assuming lockbar scale 1", table.c_str());
   }
   const float scale = (overW && s_tableWidthCm > 0) ? std::clamp(lockW / s_tableWidthCm, 0.1f, 2.f) : 1.f;
   const float widthCm = overW ? lockW : (s_tableWidthCm > 0 ? s_tableWidthCm : lockW);
   if (!overH)
      Log("Check windows: 'Custom Lockbar Height' is off in VPX - the height uses LockbarHeight=%.1f and may be wrong", lockH);

   const float a = yaw / RAD2DEG, c = std::cos(a), sn = std::sin(a);
   const float oyp = oy + ty + 5.f; // kVRLockbarToPlayfield = 5 cm
   const float dx = ox * c + oyp * sn, dy = -ox * sn + oyp * c;
   VirtualLockbar v;
   v.valid = true;
   v.widthCm = widthCm;
   v.pose = { yawQuat(a), { -dx / 100.f, (oz + lockH + tz) / 100.f, -dy / 100.f } };
   v.ty = ty;
   v.tz = tz;
   const bool changed = !g_vlb.valid || len(sub(v.pose.p, g_vlb.pose.p)) > 0.001f || std::fabs(quatYaw(v.pose.q) - quatYaw(g_vlb.pose.q)) > 0.001f
      || std::fabs(v.widthCm - g_vlb.widthCm) > 0.05f;
   g_vlb = v;
   if (changed)
   {
      Log("Virtual lockbar: middle (%.3f %.3f %.3f) yaw %.2f deg width %.1f cm [room yaw %.2f off %.1f %.1f %.1f, table off Y %.1f Z %.1f, scale %.3f, table '%s']",
         v.pose.p.x, v.pose.p.y, v.pose.p.z, yaw, widthCm, yaw, ox, oy, oz, ty, tz, scale, table.c_str());
      for (int src = 0; src < 2; src++)
         if (g_ref[src].valid)
         {
            const Pose rel = compose(inverse(v.pose), g_ref[src].A0); // reference midpoint in the lockbar frame
            Log("  %s reference vs virtual lockbar: right %.1f cm, up %.1f cm, towards player %.1f cm, yaw %.2f deg, width %.1f vs %.1f cm",
               src == 0 ? "hands" : "marker", rel.p.x * 100.f, rel.p.y * 100.f, rel.p.z * 100.f, quatYaw(rel.q) * RAD2DEG, g_ref[src].width * 100.f, widthCm);
         }
      Pose real;
      float rw;
      if (RealLockbarPose(real, rw))
      {
         const Pose rel = compose(inverse(real), v.pose);
         Log("  VPX nominal lockbar vs learned real lockbar: right %.1f cm, up %.1f cm, towards player %.1f cm, yaw %.2f deg, width %.1f vs %.1f cm",
            rel.p.x * 100.f, rel.p.y * 100.f, rel.p.z * 100.f, quatYaw(rel.q) * RAD2DEG, widthCm, rw);
      }
   }
}

// ---- learning the real lockbar: index fingertips on its front top edge, both ends, check key held ----
static double g_checkDownAt = 0;
static bool g_checkLearnDone = false;
static std::vector<Vec3> g_learnTips[2]; // app space

static void SaveAdjust();
// Controller mode: the check key held puts the lockbar (and with it the wireframe) next to the controller, which lies
// in the middle on top of the cabinet. Works however far off the model or the table currently are.
static double g_resetUntil = 0; // a reset is waiting for the controller to wake up until this time
static void LockbarFromController(XrTime time)
{
   Pose c, head;
   XrSpaceLocation loc { XR_TYPE_SPACE_LOCATION };
   const bool haveHead = g_rawViewSpace != XR_NULL_HANDLE && XR_SUCCEEDED(next_xrLocateSpace(g_rawViewSpace, g_measureSpace, time, &loc))
      && (loc.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) && (loc.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT);
   if (!haveHead || !CtLocate(time, c))
   {
      Log("Lockbar reset waiting: controller %s", haveHead ? "not tracked" : "or head not tracked");
      Notice(kYellow, 30, L"Controller schläft: kurz bewegen, hinlegen und ansehen. Der Reset folgt von selbst.");
      PlaySoundAsync(Sound::Error);
      g_resetUntil = Now() + 30.0;
      return;
   }
   g_resetUntil = 0;
   const Pose D = Dcopy();
   c = compose(D, c);
   head = compose(D, fromXr(loc.pose));
   // "away from the player": from the head to the controller, or the view direction when standing right above it
   Vec3 f = sub(c.p, head.p);
   f.y = 0;
   if (len(f) < 0.15f)
   {
      f = qrot(head.q, { 0, 0, -1 });
      f.y = 0;
   }
   if (len(f) < 0.1f)
   {
      Notice(kRed, 6, L"Reset nicht möglich: nach vorn zum Automaten schauen.");
      return;
   }
   f = scale(f, 1.f / len(f));
   const Vec3 right { -f.z, 0, f.x };
   Pose L { yawQuat(std::atan2(-right.z, right.x)), sub(c.p, scale(f, g_cfg.cabCtrlBackCm / 100.f)) };
   L.p.y = c.p.y - g_cfg.cabCtrlUpCm / 100.f;
   const float widthCm = g_cfg.cabWidthCm > 0.f ? g_cfg.cabWidthCm : g_rlb.valid ? g_rlb.widthCm : 60.f;
   // relative to the controller reference when there is one, else absolute until F9 stores it
   const bool ref = g_ref[1].valid && std::fabs(g_ref[1].width - kCtWidth) < 0.01f;
   g_rlb = { true, ref ? 1 : -1, ref ? compose(inverse(g_ref[1].A0), L) : L, widthCm };
   SaveState();
   Log("Lockbar reset from the controller: front edge middle (%.3f %.3f %.3f) yaw %.2f deg, width %.1f cm, %s", L.p.x, L.p.y, L.p.z,
      quatYaw(L.q) * RAD2DEG, widthCm, ref ? "relative to the controller reference" : "no controller reference yet");
   Notice(kGreen, 6, ref ? L"Drahtmodell am Controller neu gesetzt." : L"Drahtmodell am Controller gesetzt. Tisch ausrichten, dann F9 3 s.");
   PlaySoundAsync(Sound::Reference);
}

static void LearnRealLockbar(XrTime time)
{
   if (UseController())
   {
      LockbarFromController(time);
      return;
   }
   Pose L;
   float widthCm = 0;
   bool fromHands = false;
   const size_t n = std::min(g_learnTips[0].size(), g_learnTips[1].size());
   if (n >= 15)
   {
      Vec3 m[2];
      float spread = 0;
      for (int h = 0; h < 2; h++)
      {
         for (size_t i = 0; i < n; i++)
            m[h] = add(m[h], g_learnTips[h][i]);
         m[h] = scale(m[h], 1.f / n);
         for (size_t i = 0; i < n; i++)
            spread = std::max(spread, len(sub(g_learnTips[h][i], m[h])));
      }
      if (spread > 0.02f)
      {
         Log("Real lockbar NOT learned: fingertips moved %.1f cm while sampling", spread * 100.f);
         DbgEvent(kRed, L"Lockbar nicht angelernt: Finger haben sich bewegt (%.1f cm) - nochmal", spread * 100.f);
         return;
      }
      Vec3 x = sub(m[1], m[0]);
      const float dy = x.y;
      x.y = 0;
      widthCm = len(x) * 100.f;
      if (std::fabs(dy) > 0.05f || widthCm < 25.f || widthCm > 120.f)
      {
         Log("Real lockbar NOT learned: fingertips implausible (%.1f cm apart, height difference %.1f cm)", widthCm, dy * 100.f);
         DbgEvent(kRed, L"Lockbar nicht angelernt: Fingerspitzen %.1f cm auseinander, %.1f cm Höhenunterschied", widthCm, dy * 100.f);
         return;
      }
      L = { yawQuat(std::atan2(-x.z, x.x)), scale(add(m[0], m[1]), 0.5f) };
      fromHands = true;
   }
   else
   {
      ComputeVirtualLockbar();
      if (!g_vlb.valid)
      {
         Log("Real lockbar NOT learned: no hands and no VPX lockbar");
         DbgEvent(kRed, L"Lockbar nicht angelernt: keine Hände erkannt");
         return;
      }
      L = g_vlb.pose;
      widthCm = g_vlb.widthCm;
   }
   const int src = g_ref[1].valid ? 1 : g_ref[0].valid ? 0 : -1;
   g_rlb = { true, src, src >= 0 ? compose(inverse(g_ref[src].A0), L) : L, widthCm };
   SaveState();
   g_cfg.lbAdjRightCm = g_cfg.lbAdjUpCm = g_cfg.lbAdjTowardCm = g_cfg.lbAdjYawDeg = g_cfg.lbAdjPitchDeg = g_cfg.lbAdjRollDeg = 0.f; // belonged to the old measurement
   SaveAdjust();
   Log("Real lockbar learned from %s: middle (%.3f %.3f %.3f) yaw %.2f deg width %.1f cm, relative to %s reference (%.1f %.1f %.1f cm)",
      fromHands ? "the index fingertips" : "the VPX lockbar of the current table", L.p.x, L.p.y, L.p.z, quatYaw(L.q) * RAD2DEG, widthCm,
      src >= 0 ? kSourceName[src] : "no", g_rlb.rel.p.x * 100.f, g_rlb.rel.p.y * 100.f, g_rlb.rel.p.z * 100.f);
   if (fromHands)
      DbgEvent(kGreen, L"Echte Lockbar angelernt (%.1f cm breit) - Fenster sitzen jetzt am Cabinet", widthCm);
   else
      DbgEvent(kYellow, L"Keine Hände erkannt: Lockbar vom aktuellen Tisch übernommen (nur wenn dieser genau passt)");
   if (src < 0)
      DbgEvent(kYellow, L"Hinweis: noch keine Referenz - Lockbar gilt nur bis zur nächsten Raumänderung");
}

static void CabDestroy();
static void CheckDestroy()
{
   for (auto& g : g_ptGeom)
   {
      if (g != XR_NULL_HANDLE && pt_xrDestroyGeometryInstanceFB)
         pt_xrDestroyGeometryInstanceFB(g);
      g = XR_NULL_HANDLE;
   }
   if (g_ptMesh != XR_NULL_HANDLE)
      pt_xrDestroyTriangleMeshFB(g_ptMesh);
   if (g_ptLayer != XR_NULL_HANDLE)
      pt_xrDestroyPassthroughLayerFB(g_ptLayer);
   if (g_pt != XR_NULL_HANDLE)
      pt_xrDestroyPassthroughFB(g_pt);
   g_ptMesh = XR_NULL_HANDLE;
   g_ptLayer = XR_NULL_HANDLE;
   g_pt = XR_NULL_HANDLE;
   g_ptRunning = g_ptFailed = false;
   if (g_crossSwapchain != XR_NULL_HANDLE && next_xrDestroySwapchain)
      next_xrDestroySwapchain(g_crossSwapchain);
   g_crossSwapchain = XR_NULL_HANDLE;
   g_crossReady = g_crossFailed = false;
   g_checkOn = false;
   CabDestroy();
}

// Fine tuning with the keyboard while the check windows are on: Ctrl + keys move the model in 1 mm steps
// (with Shift 1 cm). Saved to the ini when the keys are released.
static void SaveAdjust()
{
   const std::string ini = g_dir + "CabAlign.ini";
   auto put = [&](const char* key, float value)
   {
      char b[32];
      snprintf(b, sizeof(b), "%.1f", value);
      WritePrivateProfileStringA("CabAlign", key, b, ini.c_str());
   };
   put("LockbarAdjustRightCm", g_cfg.lbAdjRightCm);
   put("LockbarAdjustUpCm", g_cfg.lbAdjUpCm);
   put("LockbarAdjustTowardPlayerCm", g_cfg.lbAdjTowardCm);
   put("LockbarAdjustYawDeg", g_cfg.lbAdjYawDeg);
   put("LockbarAdjustPitchDeg", g_cfg.lbAdjPitchDeg);
   put("LockbarAdjustRollDeg", g_cfg.lbAdjRollDeg);
   put("CabWidthCm", g_cfg.cabWidthCm);
   Log("Fine tuning tilt: pitch %.1f deg, roll %.1f deg", g_cfg.lbAdjPitchDeg, g_cfg.lbAdjRollDeg);
   Log("Fine tuning saved: right %.1f up %.1f towards player %.1f cm, yaw %.1f deg, width %.1f cm (0 = learned)", g_cfg.lbAdjRightCm,
      g_cfg.lbAdjUpCm, g_cfg.lbAdjTowardCm, g_cfg.lbAdjYawDeg, g_cfg.cabWidthCm);
}

// lockbar mode: put the table again onto the wireframe right away (no measurement: the controller has not moved)
static void RefitNow()
{
   if (!UseController() || !g_cfg.fitLockbar || !g_ref[1].valid || !RefFitsSource())
      return;
   std::lock_guard lock(g_mutex);
   Pose A0 = g_ref[1].A0;
   if (!FitReferenceToLockbar(A0))
      return;
   g_D = compose(compose(A0, inverse(g_ref[1].A0)), g_D);
   g_ref[1].A0 = A0;
   g_store[1].A0 = A0;
   g_store[1].anchor = g_startAnchor;
   if (const auto it = g_tables.find(g_table); it != g_tables.end())
   {
      it->second.A0 = A0;
      it->second.anchor = g_startAnchor;
   }
}

// Ctrl+Alt + keys: move the loaded table against the wireframe (saved for this table)
static bool TickTableNudge(double now)
{
   struct Key { int vk; float TableOffset::*value; float step; };
   static const Key keys[] = {
      { VK_LEFT, &TableOffset::right, -0.1f }, { VK_RIGHT, &TableOffset::right, 0.1f },
      { VK_UP, &TableOffset::toward, -0.1f }, { VK_DOWN, &TableOffset::toward, 0.1f },
      { VK_PRIOR, &TableOffset::up, 0.1f }, { VK_NEXT, &TableOffset::up, -0.1f },
      { VK_HOME, &TableOffset::yaw, 0.1f }, { VK_END, &TableOffset::yaw, -0.1f },
      { 'U', &TableOffset::yaw, 0.1f }, { 'O', &TableOffset::yaw, -0.1f },
   };
   static double s_next[std::size(keys)] = {};
   static bool s_dirty = false;
   const bool active = g_checkOn && UseController() && g_cfg.fitLockbar && !g_table.empty() && (GetAsyncKeyState(VK_CONTROL) & 0x8000)
      && (GetAsyncKeyState(VK_MENU) & 0x8000);
   const float factor = (GetAsyncKeyState(VK_SHIFT) & 0x8000) ? 10.f : 1.f;
   bool held = false, changed = false;
   for (size_t i = 0; i < std::size(keys); i++)
   {
      if (!active || !(GetAsyncKeyState(keys[i].vk) & 0x8000))
      {
         s_next[i] = 0;
         continue;
      }
      held = true;
      if (s_next[i] != 0 && now < s_next[i])
         continue;
      s_next[i] = now + (s_next[i] == 0 ? 0.4 : 0.08);
      if (!g_tableOff.count(g_table))
         g_tableOff[g_table] = TableOffsetFor(g_table); // start from what is shown now
      TableOffset& o = g_tableOff[g_table];
      o.*keys[i].value += keys[i].step * factor;
      changed = s_dirty = true;
   }
   if (changed)
   {
      RefitNow();
      const TableOffset& o = g_tableOff[g_table];
      wchar_t b[160];
      swprintf(b, 160, L"Tisch: rechts %.1f, hoch %.1f, zum Spieler %.1f cm, Drehung %.1f\u00b0", o.right, o.up, o.toward, o.yaw);
      Notice(kCyan, 3, b);
   }
   if (s_dirty && !held)
   {
      s_dirty = false;
      const TableOffset& o = g_tableOff[g_table];
      Log("Table offset saved for '%s': right %.1f up %.1f towards player %.1f cm, yaw %.1f deg", g_table.c_str(), o.right, o.up, o.toward, o.yaw);
      std::lock_guard lock(g_mutex);
      SaveState();
   }
   return active;
}

static void TickNudge(double now)
{
   if (TickTableNudge(now))
      return; // Ctrl+Alt belongs to the table
   struct Key { int vk; float* value; float step; };
   static const Key keys[] = {
      { VK_LEFT, &g_cfg.lbAdjRightCm, -0.1f }, { VK_RIGHT, &g_cfg.lbAdjRightCm, 0.1f },
      { VK_UP, &g_cfg.lbAdjTowardCm, -0.1f }, { VK_DOWN, &g_cfg.lbAdjTowardCm, 0.1f },
      { VK_PRIOR, &g_cfg.lbAdjUpCm, 0.1f }, { VK_NEXT, &g_cfg.lbAdjUpCm, -0.1f },
      { VK_HOME, &g_cfg.lbAdjYawDeg, 0.1f }, { VK_END, &g_cfg.lbAdjYawDeg, -0.1f },
      { 'U', &g_cfg.lbAdjYawDeg, 0.1f }, { 'O', &g_cfg.lbAdjYawDeg, -0.1f },     // turn
      { 'I', &g_cfg.lbAdjPitchDeg, -0.1f }, { 'K', &g_cfg.lbAdjPitchDeg, 0.1f }, // tilt away / towards the player
      { 'J', &g_cfg.lbAdjRollDeg, 0.1f }, { 'L', &g_cfg.lbAdjRollDeg, -0.1f },   // left / right side down
      { VK_INSERT, &g_cfg.cabWidthCm, 0.1f }, { VK_DELETE, &g_cfg.cabWidthCm, -0.1f },
   };
   static double s_next[std::size(keys)] = {};
   static bool s_dirty = false;
   const bool active = g_checkOn && (GetAsyncKeyState(VK_CONTROL) & 0x8000);
   const float factor = (GetAsyncKeyState(VK_SHIFT) & 0x8000) ? 10.f : 1.f;
   bool held = false;
   for (size_t i = 0; i < std::size(keys); i++)
   {
      if (!active || !(GetAsyncKeyState(keys[i].vk) & 0x8000))
      {
         s_next[i] = 0;
         continue;
      }
      held = true;
      if (s_next[i] != 0 && now < s_next[i])
         continue;
      s_next[i] = now + (s_next[i] == 0 ? 0.4 : 0.08); // first step, then repeat
      if (keys[i].value == &g_cfg.cabWidthCm && g_cfg.cabWidthCm <= 0.f)
         g_cfg.cabWidthCm = g_cabWidthCm > 0.f ? g_cabWidthCm : 60.f; // start from the width shown now
      *keys[i].value += keys[i].step * factor;
      s_dirty = true;
   }
   if (s_dirty && !held)
   {
      s_dirty = false;
      SaveAdjust();
   }
}

// carries out a waiting reset once the controller has been tracked and lying still for a second
static void TickPendingReset(XrTime time, double now)
{
   static Vec3 first;
   static double since = 0;
   if (g_resetUntil == 0)
   {
      since = 0;
      return;
   }
   if (now > g_resetUntil)
   {
      g_resetUntil = 0;
      Log("Lockbar reset given up: controller did not wake up");
      Notice(kRed, 6, L"Reset abgebrochen: Controller wurde nicht erkannt.");
      return;
   }
   Pose c;
   if (!CtLocate(time, c))
      since = 0;
   else if (since == 0 || len(sub(c.p, first)) > 0.01f)
   {
      first = c.p;
      since = now;
   }
   else if (now - since >= 1.0)
      LockbarFromController(time);
}

static void TickCheckKey(XrSession session, XrTime time, double now)
{
   TickPendingReset(time, now);
   TickNudge(now);
   if (g_cfg.checkKey <= 0)
      return;
   const bool down = (GetAsyncKeyState(g_cfg.checkKey) & 0x8000) != 0;
   if (down && !g_checkKeyDown)
   {
      g_checkDownAt = now;
      g_checkLearnDone = false;
      g_learnTips[0].clear();
      g_learnTips[1].clear();
   }
   if (down && !g_checkLearnDone)
   {
      const double held = now - g_checkDownAt;
      if (held >= 1.0)
      {
         int located = 0;
         if (g_handExtEnabled && !g_handsFailed && g_measureSpace != XR_NULL_HANDLE)
         {
            EnsureHandTrackers(session);
            Vec3 tip[2];
            bool p;
            if (g_hands[0] != XR_NULL_HANDLE && LocateHandPose(0, time, tip[0], p) && LocateHandPose(1, time, tip[1], p))
            {
               const Pose D = Dcopy();
               for (int h = 0; h < 2; h++)
                  g_learnTips[h].push_back(add(qrot(D.q, tip[h]), D.p));
            }
            located = (int)g_learnTips[0].size();
         }
         wchar_t b[220];
         swprintf(b, 220, L"Lockbar anlernen in %.1f s - Zeigefingerspitzen ruhig auf die vordere Oberkante, links und rechts am Ende (%s)",
            std::max(0.0, g_cfg.learnSeconds - held), located > 0 ? L"Hände erkannt" : L"keine Hände erkannt");
         g_learnStatus = b;
      }
      if (held >= g_cfg.learnSeconds)
      {
         g_checkLearnDone = true;
         g_learnStatus.clear();
         LearnRealLockbar(time);
         g_checkOn = true;
         g_checkLastRead = -100;
      }
   }
   if (!down && g_checkKeyDown)
   {
      if (!g_checkLearnDone && !g_learnStatus.empty())
         DbgEvent(kGrey, L"Lockbar anlernen abgebrochen");
      g_learnStatus.clear();
   }
   if (!down && g_checkKeyDown && !g_checkLearnDone && now - g_checkDownAt < 1.0)
   {
      g_checkOn = !g_checkOn;
      Log("Check windows %s", g_checkOn ? "ON" : "OFF");
      if (g_checkOn)
      {
         g_checkLastRead = -100;
         if (g_ptFailed && g_ptLayer == XR_NULL_HANDLE)
         {
            g_ptFailed = false; // retry passthrough (e.g. after enabling it in the Meta Quest Link app)
            if (g_pt != XR_NULL_HANDLE)
               pt_xrDestroyPassthroughFB(g_pt);
            g_pt = XR_NULL_HANDLE;
         }
         if (!g_ptExtEnabled)
            DbgEvent(kRed, L"Kontrollfenster nicht m\u00f6glich: Passthrough wird von der Laufzeit nicht angeboten");
      }
   }
   g_checkKeyDown = down;
}

static bool CrossCreate(XrSession session)
{
   if (g_crossReady)
      return true;
   if (g_crossFailed || !g_d3dDevice)
      return false;
   g_crossFailed = true;
   uint32_t n = 0;
   next_xrEnumerateSwapchainFormats(session, 0, &n, nullptr);
   std::vector<int64_t> formats(n);
   next_xrEnumerateSwapchainFormats(session, n, &n, formats.data());
   int64_t fmt = 0;
   for (int64_t w : { (int64_t)DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, (int64_t)DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, (int64_t)DXGI_FORMAT_R8G8B8A8_UNORM, (int64_t)DXGI_FORMAT_B8G8R8A8_UNORM })
   {
      for (int64_t f : formats)
         if (f == w)
            fmt = w;
      if (fmt)
         break;
   }
   if (!fmt)
      return false;
   const bool rb = fmt == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || fmt == DXGI_FORMAT_R8G8B8A8_UNORM;
   XrSwapchainCreateInfo ci { XR_TYPE_SWAPCHAIN_CREATE_INFO };
   ci.usageFlags = XR_SWAPCHAIN_USAGE_SAMPLED_BIT | XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
   ci.format = fmt;
   ci.sampleCount = 1;
   ci.width = kCrossTex;
   ci.height = kCrossTex;
   ci.faceCount = 1;
   ci.arraySize = 1;
   ci.mipCount = 1;
   if (XR_FAILED(next_xrCreateSwapchain(session, &ci, &g_crossSwapchain)))
   {
      g_crossSwapchain = XR_NULL_HANDLE;
      return false;
   }
   n = 0;
   next_xrEnumerateSwapchainImages(g_crossSwapchain, 0, &n, nullptr);
   std::vector<XrSwapchainImageD3D11KHR> imgs(n, XrSwapchainImageD3D11KHR { XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR });
   if (n == 0 || XR_FAILED(next_xrEnumerateSwapchainImages(g_crossSwapchain, n, &n, (XrSwapchainImageBaseHeader*)imgs.data())))
      return false;
   // yellow frame + crosshair with an open center (so the real mark stays visible), premultiplied alpha
   std::vector<uint32_t> px((size_t)kCrossTex * kCrossTex, 0);
   const uint32_t r = 255, g = 225, b = 40, al = 255;
   const uint32_t col = rb ? (r | (g << 8) | (b << 16) | (al << 24)) : (b | (g << 8) | (r << 16) | (al << 24));
   const int m = kCrossTex / 2;
   for (int y = 0; y < kCrossTex; y++)
      for (int x = 0; x < kCrossTex; x++)
      {
         const bool frame = x < 4 || y < 4 || x >= kCrossTex - 4 || y >= kCrossTex - 4;
         const bool hline = std::abs(y - m) <= 1 && std::abs(x - m) > 10;
         const bool vline = std::abs(x - m) <= 1 && std::abs(y - m) > 10;
         if (frame || hline || vline)
            px[(size_t)y * kCrossTex + x] = col;
      }
   // upload into every image so any of them can be shown
   for (uint32_t i = 0; i < n; i++)
   {
      uint32_t idx = 0;
      XrSwapchainImageAcquireInfo ai { XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO };
      if (XR_FAILED(next_xrAcquireSwapchainImage(g_crossSwapchain, &ai, &idx)) || idx >= n)
         return false;
      XrSwapchainImageWaitInfo wi { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO };
      wi.timeout = XR_INFINITE_DURATION;
      if (XR_SUCCEEDED(next_xrWaitSwapchainImage(g_crossSwapchain, &wi)))
      {
         ID3D11DeviceContext* ctx = nullptr;
         g_d3dDevice->GetImmediateContext(&ctx);
         if (ctx)
         {
            ID3D11Multithread* mt = nullptr;
            ctx->QueryInterface(kIID_ID3D11Multithread, (void**)&mt);
            if (mt)
               mt->Enter();
            ctx->UpdateSubresource(imgs[idx].texture, 0, nullptr, px.data(), kCrossTex * 4, 0);
            if (mt)
            {
               mt->Leave();
               mt->Release();
            }
            ctx->Release();
         }
      }
      XrSwapchainImageReleaseInfo ri { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
      next_xrReleaseSwapchainImage(g_crossSwapchain, &ri);
   }
   g_crossReady = true;
   g_crossFailed = false;
   return true;
}

static bool PassthroughEnsure(XrSession session)
{
   if (g_ptLayer != XR_NULL_HANDLE)
      return true;
   if (g_ptFailed || !g_ptExtEnabled || g_measureSpace == XR_NULL_HANDLE)
      return false;
   g_ptFailed = true;
   XrPassthroughCreateInfoFB pci { XR_TYPE_PASSTHROUGH_CREATE_INFO_FB };
   XrResult r = pt_xrCreatePassthroughFB(session, &pci, &g_pt);
   if (XR_FAILED(r))
   {
      Log("Check windows: xrCreatePassthroughFB failed (%d) - is 'Passthrough over Meta Quest Link' enabled in the Meta Quest Link app (Settings > Beta)?", (int)r);
      DbgEvent(kRed, L"Passthrough nicht verf\u00fcgbar: in der Meta-Quest-Link-App unter Einstellungen > Beta 'Passthrough \u00fcber Meta Quest Link' einschalten");
      g_pt = XR_NULL_HANDLE;
      return false;
   }
   XrPassthroughLayerCreateInfoFB lci { XR_TYPE_PASSTHROUGH_LAYER_CREATE_INFO_FB };
   lci.passthrough = g_pt;
   lci.purpose = XR_PASSTHROUGH_LAYER_PURPOSE_PROJECTED_FB;
   r = pt_xrCreatePassthroughLayerFB(session, &lci, &g_ptLayer);
   if (XR_FAILED(r))
   {
      Log("Check windows: xrCreatePassthroughLayerFB failed (%d)", (int)r);
      g_ptLayer = XR_NULL_HANDLE;
      return false;
   }
   static const XrVector3f verts[4] = { { -0.5f, -0.5f, 0.f }, { 0.5f, -0.5f, 0.f }, { 0.5f, 0.5f, 0.f }, { -0.5f, 0.5f, 0.f } };
   static const uint32_t idx[6] = { 0, 1, 2, 0, 2, 3 };
   XrTriangleMeshCreateInfoFB mci { XR_TYPE_TRIANGLE_MESH_CREATE_INFO_FB };
   mci.windingOrder = XR_WINDING_ORDER_UNKNOWN_FB;
   mci.vertexCount = 4;
   mci.vertexBuffer = verts;
   mci.triangleCount = 2;
   mci.indexBuffer = idx;
   r = pt_xrCreateTriangleMeshFB(session, &mci, &g_ptMesh);
   if (XR_FAILED(r))
   {
      Log("Check windows: xrCreateTriangleMeshFB failed (%d)", (int)r);
      g_ptMesh = XR_NULL_HANDLE;
      return false;
   }
   for (int i = 0; i < kMaxGeom; i++)
   {
      XrGeometryInstanceCreateInfoFB gci { XR_TYPE_GEOMETRY_INSTANCE_CREATE_INFO_FB };
      gci.layer = g_ptLayer;
      gci.mesh = g_ptMesh;
      gci.baseSpace = g_measureSpace;
      gci.pose = { { 0, 0, 0, 1 }, { 0, -100.f, 0 } }; // parked far away until placed
      gci.scale = { 0.01f, 0.01f, 1.f };
      r = pt_xrCreateGeometryInstanceFB(session, &gci, &g_ptGeom[i]);
      if (XR_FAILED(r))
      {
         Log("Check windows: xrCreateGeometryInstanceFB failed (%d)", (int)r);
         g_ptGeom[i] = XR_NULL_HANDLE;
         return false;
      }
   }
   g_ptFailed = false;
   Log("Check windows: passthrough ready");
   return true;
}

// local window poses in the lockbar frame
static int CheckWindowPoses(Pose out[kMaxWindows], float widthCm, bool real)
{
   const float hw = widthCm / 200.f;
   const Quat flat { -0.70710678f, 0.f, 0.f, 0.70710678f }; // quad normal +Z -> up, texture up -> backbox
   // real anchor: origin is the front top edge -> top windows a bit behind it, front windows on the front face
   const float topZ = real ? -g_cfg.topInsetCm / 100.f : 0.f;
   const float frontZ = real ? 0.005f : g_cfg.frontOutCm / 100.f;
   int n = 0;
   for (float x : { -hw, 0.f, hw })
      out[n++] = { flat, { x, 0.f, topZ } };
   if (g_cfg.checkFront)
      for (float x : { -hw, 0.f, hw })
         out[n++] = { Quat {}, { x, -g_cfg.frontDropCm / 100.f, frontZ } };
   return n;
}

// returns the number of crosshair quads written; passthrough layer in ptLayer when active
static int CheckTick(XrSession session, XrTime time, XrCompositionLayerPassthroughFB& ptLayer, XrCompositionLayerQuad quads[kMaxWindows], bool& ptActive)
{
   ptActive = false;
   g_cabShow = false;
   const bool want = g_checkOn && g_measureSpace != XR_NULL_HANDLE;
   if (!want)
   {
      if (g_ptRunning)
      {
         pt_xrPassthroughLayerPauseFB(g_ptLayer);
         pt_xrPassthroughPauseFB(g_pt);
         g_ptRunning = false;
      }
      return 0;
   }
   const double now = Now();
   if (now - g_checkLastRead >= 2.0)
   {
      g_checkLastRead = now;
      ComputeVirtualLockbar();
   }
   Pose anchor;
   float widthCm = 0;
   const bool real = g_cfg.checkAnchor != 0 && RealLockbarPose(anchor, widthCm);
   if (!real)
   {
      if (!g_vlb.valid)
         return 0;
      anchor = compose(g_vlb.pose, LockbarAdjust());
      widthCm = g_vlb.widthCm;
   }
   if (g_cfg.cabWidthCm > 0.f)
      widthCm = g_cfg.cabWidthCm; // corrected width: windows and model agree
   {
      static int s_lastMode = -1;
      const int mode = real ? 1 : 0;
      if (mode != s_lastMode)
      {
         s_lastMode = mode;
         Log("Check windows anchored to the %s lockbar", real ? "learned real" : "VPX nominal");
      }
      wchar_t b[260];
      if (real)
         swprintf(b, 260, L"Fenster am echten Cabinet (F7 aus, F7 %.0f s = neu anlernen) - Tisch angleichen: VPX Tisch-Offset Y %.1f / Z %.1f cm",
            g_cfg.learnSeconds, g_vlb.ty, g_vlb.tz);
      else if (g_cfg.checkAnchor != 0 && g_rlb.valid)
         swprintf(b, 260, L"Angelernte Lockbar gehört zu einer fehlenden Referenz - Fenster an VPX-Soll-Lockbar. Neu anlernen: F7 %.0f s halten",
            g_cfg.learnSeconds);
      else if (g_cfg.checkAnchor != 0)
         swprintf(b, 260, L"Echte Lockbar noch nicht angelernt - Fenster an VPX-Soll-Lockbar. Anlernen: ausrichten, Zeigefinger an die Lockbar-Enden, F7 %.0f s halten",
            g_cfg.learnSeconds);
      else
         swprintf(b, 260, L"Fenster an VPX-Soll-Lockbar (F7 aus) - Lockbar %.1f cm, Tisch-Offset Y %.1f / Z %.1f cm", widthCm, g_vlb.ty, g_vlb.tz);
      g_checkStatus = b;
   }
   const Pose iD = inverse(Dcopy());
   Pose local[kMaxWindows];
   const int n = CheckWindowPoses(local, widthCm, real);
   const float size = g_cfg.checkWindowCm / 100.f;
   g_cabShow = g_cfg.cabModel != 0;
   g_cabAnchor = compose(iD, anchor);
   g_cabWidthCm = widthCm;

   if (PassthroughEnsure(session))
   {
      if (!g_ptRunning)
      {
         pt_xrPassthroughStartFB(g_pt);
         pt_xrPassthroughLayerResumeFB(g_ptLayer);
         g_ptRunning = true;
      }
      cab::Model model;
      if (g_cabShow && g_cfg.cabWindowCm > 0.f)
      {
         cab::Dim dim = g_cfg.cab;
         dim.width = g_cabWidthCm;
         const bool noFlip[cab::kFaces] = {};
         model = cab::Build(dim, noFlip);
      }
      for (int i = 0; i < kMaxGeom; i++)
      {
         XrGeometryInstanceTransformFB t { XR_TYPE_GEOMETRY_INSTANCE_TRANSFORM_FB };
         t.baseSpace = g_measureSpace;
         t.time = time;
         if (i < n)
         {
            t.pose = toXr(compose(iD, compose(anchor, local[i])));
            t.scale = { size, size, 1.f };
         }
         else if (i >= kMaxWindows && i - kMaxWindows < (int)model.windows.size())
         {
            const cab::Window& w = model.windows[i - kMaxWindows];
            const bool side = w.face == cab::Left || w.face == cab::Right;
            const Pose window { side ? yawQuat(1.57079633f) : Quat {}, { w.center.x, w.center.y, w.center.z } };
            const float ws = g_cfg.cabWindowCm / 100.f;
            t.pose = toXr(compose(g_cabAnchor, window));
            t.scale = { ws, ws, 1.f };
         }
         else
         {
            t.pose = { { 0, 0, 0, 1 }, { 0, -100.f, 0 } };
            t.scale = { 0.01f, 0.01f, 1.f };
         }
         pt_xrGeometryInstanceSetTransformFB(g_ptGeom[i], &t);
      }
      ptLayer = { XR_TYPE_COMPOSITION_LAYER_PASSTHROUGH_FB };
      ptLayer.flags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
      ptLayer.layerHandle = g_ptLayer;
      ptActive = true;
   }
   if (!CrossCreate(session))
      return 0;
   for (int i = 0; i < n; i++)
   {
      quads[i] = { XR_TYPE_COMPOSITION_LAYER_QUAD };
      quads[i].layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
      quads[i].space = g_measureSpace;
      quads[i].eyeVisibility = XR_EYE_VISIBILITY_BOTH;
      quads[i].subImage.swapchain = g_crossSwapchain;
      quads[i].subImage.imageRect = { { 0, 0 }, { kCrossTex, kCrossTex } };
      quads[i].pose = toXr(compose(iD, compose(anchor, local[i])));
      quads[i].size = { size, size };
   }
   return n;
}

// ---------------------------------------------------------------------------------------------------------------------
// Cabinet wireframe: one quad layer per face of the model, all four faces share one texture (one tile each)

static constexpr int kCabTex = 1024;
static XrSwapchain g_cabSwapchain = XR_NULL_HANDLE;
static std::vector<XrSwapchainImageD3D11KHR> g_cabImages;
static bool g_cabFailed = false, g_cabSwapRB = false, g_cabDrawn = false;
static float g_cabDrawnWidthCm = 0;
static bool g_cabDrawnFlip[cab::kFaces] = {};
static cab::Model g_cabModel;

static void CabDestroy()
{
   if (g_cabSwapchain != XR_NULL_HANDLE && next_xrDestroySwapchain)
      next_xrDestroySwapchain(g_cabSwapchain);
   g_cabSwapchain = XR_NULL_HANDLE;
   g_cabImages.clear();
   g_cabFailed = g_cabDrawn = false;
}

static bool CabCreate(XrSession session)
{
   if (g_cabSwapchain != XR_NULL_HANDLE)
      return !g_cabFailed;
   if (g_cabFailed || !g_d3dDevice || !next_xrCreateSwapchain || !next_xrEnumerateSwapchainFormats)
      return false;
   g_cabFailed = true;
   uint32_t n = 0;
   next_xrEnumerateSwapchainFormats(session, 0, &n, nullptr);
   std::vector<int64_t> formats(n);
   next_xrEnumerateSwapchainFormats(session, n, &n, formats.data());
   int64_t fmt = 0;
   for (int64_t w : { (int64_t)DXGI_FORMAT_R8G8B8A8_UNORM_SRGB, (int64_t)DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, (int64_t)DXGI_FORMAT_R8G8B8A8_UNORM, (int64_t)DXGI_FORMAT_B8G8R8A8_UNORM })
   {
      for (int64_t f : formats)
         if (f == w)
            fmt = w;
      if (fmt)
         break;
   }
   if (!fmt)
      return false;
   g_cabSwapRB = fmt == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || fmt == DXGI_FORMAT_R8G8B8A8_UNORM;
   XrSwapchainCreateInfo ci { XR_TYPE_SWAPCHAIN_CREATE_INFO };
   ci.usageFlags = XR_SWAPCHAIN_USAGE_SAMPLED_BIT | XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT;
   ci.format = fmt;
   ci.sampleCount = 1;
   ci.width = cab::kFaces * kCabTex;
   ci.height = kCabTex;
   ci.faceCount = 1;
   ci.arraySize = 1;
   ci.mipCount = 1;
   if (XR_FAILED(next_xrCreateSwapchain(session, &ci, &g_cabSwapchain)))
   {
      Log("Cabinet model: xrCreateSwapchain failed");
      g_cabSwapchain = XR_NULL_HANDLE;
      return false;
   }
   n = 0;
   next_xrEnumerateSwapchainImages(g_cabSwapchain, 0, &n, nullptr);
   g_cabImages.assign(n, XrSwapchainImageD3D11KHR { XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR });
   if (n == 0 || XR_FAILED(next_xrEnumerateSwapchainImages(g_cabSwapchain, n, &n, (XrSwapchainImageBaseHeader*)g_cabImages.data())))
      return false;
   g_cabFailed = false;
   Log("Cabinet model ready");
   return true;
}

// draws the lines of all faces and uploads them; only needed when the dimensions or the viewing side change
static bool CabUpload(const cab::Model& model, float lineM)
{
   const int texW = cab::kFaces * kCabTex;
   std::vector<uint32_t> px((size_t)texW * kCabTex, 0);
   static const uint32_t rgb[4][3] = { { 255, 225, 40 }, { 90, 200, 255 }, { 190, 190, 190 }, { 90, 255, 110 } };
   for (int i = 0; i < cab::kFaces; i++)
   {
      const cab::Face& f = model.face[i];
      if (!f.used)
         continue;
      const float sx = kCabTex / f.w, sy = kCabTex / f.h; // pixels per meter
      for (const cab::Line& l : f.lines)
      {
         const uint32_t* c = rgb[l.color];
         const uint32_t col = g_cabSwapRB ? (c[0] | (c[1] << 8) | (c[2] << 16) | 0xFF000000u) : (c[2] | (c[1] << 8) | (c[0] << 16) | 0xFF000000u);
         // every pixel closer to the segment than half the line width (measured in meters: pixels are not square)
         const float half = lineM / 2, dx = l.a1 - l.a0, dy = l.b1 - l.b0, l2 = dx * dx + dy * dy;
         const int x0 = std::max(0, (int)((std::min(l.a0, l.a1) - half + f.w / 2) * sx)), x1 = std::min(kCabTex - 1, (int)((std::max(l.a0, l.a1) + half + f.w / 2) * sx) + 1);
         const int y0 = std::max(0, (int)((f.h / 2 - std::max(l.b0, l.b1) - half) * sy)), y1 = std::min(kCabTex - 1, (int)((f.h / 2 - std::min(l.b0, l.b1) + half) * sy) + 1);
         for (int y = y0; y <= y1; y++)
            for (int x = x0; x <= x1; x++)
            {
               const float a = (x + 0.5f) / sx - f.w / 2, b = f.h / 2 - (y + 0.5f) / sy;
               const float t = l2 > 0 ? std::clamp(((a - l.a0) * dx + (b - l.b0) * dy) / l2, 0.f, 1.f) : 0.f;
               const float ex = a - (l.a0 + t * dx), ey = b - (l.b0 + t * dy);
               if (ex * ex + ey * ey <= half * half)
                  px[(size_t)y * texW + i * kCabTex + x] = col;
            }
      }
   }
   uint32_t idx = 0;
   XrSwapchainImageAcquireInfo ai { XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO };
   if (XR_FAILED(next_xrAcquireSwapchainImage(g_cabSwapchain, &ai, &idx)) || idx >= g_cabImages.size())
      return false;
   XrSwapchainImageWaitInfo wi { XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO };
   wi.timeout = XR_INFINITE_DURATION;
   bool ok = false;
   if (XR_SUCCEEDED(next_xrWaitSwapchainImage(g_cabSwapchain, &wi)))
   {
      ID3D11DeviceContext* ctx = nullptr;
      g_d3dDevice->GetImmediateContext(&ctx);
      if (ctx)
      {
         ID3D11Multithread* mt = nullptr;
         ctx->QueryInterface(kIID_ID3D11Multithread, (void**)&mt);
         if (mt)
            mt->Enter();
         ctx->UpdateSubresource(g_cabImages[idx].texture, 0, nullptr, px.data(), texW * 4, 0);
         if (mt)
         {
            mt->Leave();
            mt->Release();
         }
         ctx->Release();
         ok = true;
      }
   }
   XrSwapchainImageReleaseInfo ri { XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO };
   next_xrReleaseSwapchainImage(g_cabSwapchain, &ri);
   return ok;
}

// returns the number of quads written (needs g_cabShow / g_cabAnchor from CheckTick)
static int CabTick(XrSession session, XrTime time, XrCompositionLayerQuad quads[cab::kFaces])
{
   if (!g_cabShow || !CabCreate(session))
      return 0;
   cab::Dim dim = g_cfg.cab;
   dim.width = g_cabWidthCm;
   bool flip[cab::kFaces];
   std::copy(g_cabDrawnFlip, g_cabDrawnFlip + cab::kFaces, flip);
   XrSpaceLocation head { XR_TYPE_SPACE_LOCATION };
   if (g_rawViewSpace != XR_NULL_HANDLE && XR_SUCCEEDED(next_xrLocateSpace(g_rawViewSpace, g_measureSpace, time, &head))
      && (head.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT))
   {
      const Vec3 h = compose(inverse(g_cabAnchor), fromXr(head.pose)).p;
      cab::Sides(dim, { h.x, h.y, h.z }, flip);
   }
   if (!g_cabDrawn || std::fabs(g_cabWidthCm - g_cabDrawnWidthCm) > 0.05f || !std::equal(flip, flip + cab::kFaces, g_cabDrawnFlip))
   {
      g_cabModel = cab::Build(dim, flip);
      if (!CabUpload(g_cabModel, dim.line / 100.f))
         return 0;
      g_cabDrawn = true;
      g_cabDrawnWidthCm = g_cabWidthCm;
      std::copy(flip, flip + cab::kFaces, g_cabDrawnFlip);
   }
   int n = 0;
   for (int i = 0; i < cab::kFaces; i++)
   {
      const cab::Face& f = g_cabModel.face[i];
      if (!f.used)
         continue;
      auto V = [](cab::P3 p) { return Vec3 { p.x, p.y, p.z }; };
      const Pose local { QuatFromBasis(V(f.u), V(f.v), V(f.n)), V(f.center) };
      XrCompositionLayerQuad& q = quads[n++];
      q = { XR_TYPE_COMPOSITION_LAYER_QUAD };
      q.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
      q.space = g_measureSpace;
      q.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
      q.subImage.swapchain = g_cabSwapchain;
      q.subImage.imageRect = { { i * kCabTex, 0 }, { kCabTex, kCabTex } };
      q.pose = toXr(compose(g_cabAnchor, local));
      q.size = { f.w, f.h };
   }
   return n;
}

// ---------------------------------------------------------------------------------------------------------------------
// Hooked OpenXR functions

#include "controllertest.h"

static XrResult XRAPI_CALL Hook_xrGetSystem(XrInstance instance, const XrSystemGetInfo* info, XrSystemId* systemId)
{
   const XrResult r = next_xrGetSystem(instance, info, systemId);
   if (XR_SUCCEEDED(r) && info && info->formFactor == XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY)
      g_systemId = *systemId;
   return r;
}

static XrResult XRAPI_CALL Hook_xrCreateReferenceSpace(XrSession session, const XrReferenceSpaceCreateInfo* ci, XrSpace* space)
{
   const XrResult r = next_xrCreateReferenceSpace(session, ci, space);
   if (XR_SUCCEEDED(r) && ci && ci->referenceSpaceType == XR_REFERENCE_SPACE_TYPE_VIEW)
   {
      std::lock_guard lock(g_mutex);
      g_appViewSpaces.insert((uint64_t)*space);
   }
   if (XR_SUCCEEDED(r) && ci
      && (ci->referenceSpaceType == XR_REFERENCE_SPACE_TYPE_LOCAL || ci->referenceSpaceType == XR_REFERENCE_SPACE_TYPE_STAGE
         || ci->referenceSpaceType == XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR_EXT))
   {
      std::lock_guard lock(g_mutex);
      g_corrected.insert((uint64_t)*space);
      if (g_appSpaceType == XR_REFERENCE_SPACE_TYPE_MAX_ENUM)
      {
         g_appSpaceType = ci->referenceSpaceType;
         if (g_savedSpaceType >= 0 && g_savedSpaceType != (int)g_appSpaceType)
         {
            Log("Space type changed (%d -> %d): stored alignment discarded", g_savedSpaceType, (int)g_appSpaceType);
            g_D = Pose {};
            g_ref[0].valid = g_ref[1].valid = false;
            g_store[0].valid = g_store[1].valid = false;
            g_tables.clear();
         }
      }
      Log("App reference space type %d registered (correction yaw %.2f deg, pos %.3f %.3f %.3f)", (int)ci->referenceSpaceType, quatYaw(g_D.q) * RAD2DEG,
         g_D.p.x, g_D.p.y, g_D.p.z);
   }
   return r;
}

static XrResult XRAPI_CALL Hook_xrDestroySpace(XrSpace space)
{
   {
      std::lock_guard lock(g_mutex);
      g_corrected.erase((uint64_t)space);
      g_appViewSpaces.erase((uint64_t)space);
   }
   return next_xrDestroySpace(space);
}

static XrResult XRAPI_CALL Hook_xrCreateSession(XrInstance instance, const XrSessionCreateInfo* ci, XrSession* session)
{
   const XrResult r = next_xrCreateSession(instance, ci, session);
   if (XR_SUCCEEDED(r))
   {
      g_handsFailed = false;
      g_markersFailed = false;
      g_markerSnapshotsLogged = 0;
      g_sessionStart = Now();
      g_autoDone = false;
      g_sessionAligned = false;
      g_autoNextTry = 0;
      g_resumeRequest = false;
      g_headsetAway = false;
      g_wasFocused = false;
      g_autoUnlimited = false;
      g_autoCandValid = false;
      g_singleDone = false;
      g_autoFails = 0;
      g_lastTick = g_headLostSince = 0;
      for (const XrBaseInStructure* n = ci ? (const XrBaseInStructure*)ci->next : nullptr; n; n = n->next)
         if (n->type == XR_TYPE_GRAPHICS_BINDING_D3D11_KHR && ((const XrGraphicsBindingD3D11KHR*)n)->device)
         {
            g_d3dDevice = ((const XrGraphicsBindingD3D11KHR*)n)->device;
            g_d3dDevice->AddRef();
            // the panel texture is updated from the thread calling xrEndFrame: make the immediate context thread safe
            ID3D11DeviceContext* ctx = nullptr;
            g_d3dDevice->GetImmediateContext(&ctx);
            ID3D11Multithread* mt = nullptr;
            if (ctx && SUCCEEDED(ctx->QueryInterface(kIID_ID3D11Multithread, (void**)&mt)) && mt)
            {
               mt->SetMultithreadProtected(TRUE);
               mt->Release();
            }
            if (ctx)
               ctx->Release();
         }
      if (!g_d3dDevice)
         Log("Debug panel: app does not use D3D11 - panel not available");
   }
   return r;
}

static XrResult XRAPI_CALL Hook_xrDestroySession(XrSession session)
{
   for (auto& h : g_hands)
      if (h != XR_NULL_HANDLE)
      {
         next_xrDestroyHandTrackerEXT(h);
         h = XR_NULL_HANDLE;
      }
   MarkerDestroy();
   CtSessionEnd();
   if (g_rawViewSpace != XR_NULL_HANDLE)
   {
      next_xrDestroySpace(g_rawViewSpace);
      g_rawViewSpace = XR_NULL_HANDLE;
   }
   if (g_measureSpace != XR_NULL_HANDLE)
   {
      next_xrDestroySpace(g_measureSpace);
      g_measureSpace = XR_NULL_HANDLE;
   }
   g_phase = Phase::Idle;
   PanelDestroy();
   return next_xrDestroySession(session);
}

static XrResult XRAPI_CALL Hook_xrLocateViews(XrSession session, const XrViewLocateInfo* info, XrViewState* state, uint32_t cap, uint32_t* count, XrView* views)
{
   const XrResult r = next_xrLocateViews(session, info, state, cap, count, views);
   if (XR_SUCCEEDED(r) && views && cap > 0 && info && IsCorrected(info->space))
   {
      const Pose D = Dcopy();
      if (!isIdentity(D))
         for (uint32_t i = 0; i < *count && i < cap; i++)
            views[i].pose = toXr(compose(D, fromXr(views[i].pose)));
   }
   return r;
}

static XrResult XRAPI_CALL Hook_xrLocateSpace(XrSpace space, XrSpace baseSpace, XrTime time, XrSpaceLocation* location)
{
   const XrResult r = next_xrLocateSpace(space, baseSpace, time, location);
   if (XR_FAILED(r) || !location)
      return r;
   const bool sc = IsCorrected(space), bc = IsCorrected(baseSpace);

   // UI anchor: VPX locates its VIEW space only to place the UI panel. A single call after a pause means the
   // interactive panel (launcher / menu) is being anchored: answer with the stored viewpoint. Calls on
   // consecutive frames are head locked overlays (performance overlay, notifications): leave them alone.
   if (g_cfg.uiAnchor && bc)
   {
      bool isView;
      Pose uiHead;
      bool valid;
      {
         std::lock_guard lock(g_mutex);
         isView = g_appViewSpaces.count((uint64_t)space) != 0;
         uiHead = ToCurrentRoom(g_uiAnchorRoom, g_uiHead);
         valid = g_uiHeadValid;
         Pose bar;
         float widthCm;
         if (g_cfg.uiOnModel && RealLockbarPose(bar, widthCm))
         {
            // level view towards the backbox from a fixed point above the lockbar: VPX puts the panel in front of it
            const Pose eye { Quat {}, { g_cfg.uiEyeRightCm / 100.f, g_cfg.uiEyeUpCm / 100.f, g_cfg.uiEyeTowardCm / 100.f } };
            uiHead = compose(bar, eye);
            uiHead.q = yawQuat(quatYaw(bar.q));
            if (g_cfg.uiOnRails && g_cfg.cab.railLength > 0.f)
            {
               // VPX puts the panel straight in front of the view: look perpendicularly down onto the rails' plane
               // from UiRailDistanceCm above it, with "up" pointing up the rails, so the panel lies flat on them
               const float a = g_cfg.cab.railAngle / RAD2DEG, s = std::sin(a), c = std::cos(a);
               const Vec3 along { 0, s, -c }, normal { 0, c, s };
               const Vec3 mid = add({ 0, 0, -g_cfg.cab.lockbarDepth / 100.f }, scale(along, g_cfg.uiRailAlongCm / 100.f));
               const Pose local { QuatFromBasis({ 1, 0, 0 }, along, normal), add(mid, scale(normal, g_cfg.uiRailDistanceCm / 100.f)) };
               uiHead = compose(bar, local);
            }
            valid = true;
         }
      }
      if (isView)
      {
         const double now = Now();
         const bool anchoring = now - g_lastViewLocate > 0.25;
         g_lastViewLocate = now;
         if (valid && anchoring && g_cfg.uiMaxDistance > 0.f)
         {
            // only use the stored viewpoint when the player is actually standing near it
            const Pose head = compose(Dcopy(), fromXr(location->pose));
            const float dx = head.p.x - uiHead.p.x, dz = head.p.z - uiHead.p.z;
            const float dist = std::sqrt(dx * dx + dz * dz);
            if (dist > g_cfg.uiMaxDistance)
            {
               valid = false;
               DbgEvent(kYellow, L"Men\u00fc-Standpunkt ignoriert: %.2f m entfernt (Grenze %.2f m)", dist, g_cfg.uiMaxDistance);
               Log("UI anchor skipped: you are %.2f m away from the stored viewpoint (limit %.2f m). Align the table or store it again with the UI key.",
                  dist, g_cfg.uiMaxDistance);
            }
         }
         if (valid && anchoring)
         {
            location->pose = toXr(uiHead);
            location->locationFlags |= XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT
               | XR_SPACE_LOCATION_POSITION_TRACKED_BIT | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
            return r;
         }
      }
   }

   if (sc == bc)
      return r;
   const Pose D = Dcopy();
   if (isIdentity(D))
      return r;
   if (bc) // something (head, controller...) located in a corrected space
   {
      location->pose = toXr(compose(D, fromXr(location->pose)));
      for (XrBaseOutStructure* n = (XrBaseOutStructure*)location->next; n; n = n->next)
         if (n->type == XR_TYPE_SPACE_VELOCITY)
         {
            XrSpaceVelocity* v = (XrSpaceVelocity*)n;
            v->linearVelocity = rotXr(D.q, v->linearVelocity);
            v->angularVelocity = rotXr(D.q, v->angularVelocity);
         }
   }
   else // corrected space located in a raw space
      location->pose = toXr(compose(fromXr(location->pose), inverse(D)));
   return r;
}

static uint32_t MaxLayers()
{
   static uint32_t s_max = 0;
   if (s_max == 0 && g_systemId != XR_NULL_SYSTEM_ID)
   {
      PFN_xrGetSystemProperties get = nullptr;
      XrSystemProperties props { XR_TYPE_SYSTEM_PROPERTIES };
      if (XR_SUCCEEDED(next_xrGetInstanceProcAddr(g_instance, "xrGetSystemProperties", (PFN_xrVoidFunction*)&get)) && get
         && XR_SUCCEEDED(get(g_instance, g_systemId, &props)))
      {
         s_max = props.graphicsProperties.maxLayerCount;
         Log("Composition layer limit of the runtime: %u", s_max);
      }
   }
   return s_max ? s_max : XR_MIN_COMPOSITION_LAYERS_SUPPORTED;
}

static XrResult XRAPI_CALL Hook_xrEndFrame(XrSession session, const XrFrameEndInfo* info)
{
   if (info)
   {
      Tick(session, info->displayTime);
      CtTick(session, info->displayTime, Now());
   }

   if (!info)
      return next_xrEndFrame(session, info);
   // which layers VPX submits (logged when that changes): is the menu a layer of its own?
   {
      static std::string last;
      std::string sig;
      char b[200];
      for (uint32_t i = 0; i < info->layerCount; i++)
      {
         const XrCompositionLayerBaseHeader* l = info->layers[i];
         if (!l)
            continue;
         if (l->type == XR_TYPE_COMPOSITION_LAYER_QUAD)
         {
            const XrCompositionLayerQuad* q = (const XrCompositionLayerQuad*)l;
            snprintf(b, sizeof(b), " quad(%.2fx%.2f m, space %s)", q->size.width, q->size.height, IsCorrected(q->space) ? "stage" : "other");
         }
         else if (l->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION)
            snprintf(b, sizeof(b), " projection");
         else
            snprintf(b, sizeof(b), " type%d", (int)l->type);
         sig += b;
      }
      if (sig != last)
      {
         last = sig;
         Log("VPX layers:%s", sig.empty() ? " none" : sig.c_str());
      }
   }
   const bool panel = PanelTick(session);
   const bool handViz = HandVizTick(session, info->displayTime);
   XrCompositionLayerPassthroughFB ptLayer { XR_TYPE_COMPOSITION_LAYER_PASSTHROUGH_FB };
   XrCompositionLayerQuad crossQuads[kMaxWindows];
   bool ptActive = false;
   const int crossCount = CheckTick(session, info->displayTime, ptLayer, crossQuads, ptActive);
   XrCompositionLayerQuad cabQuads[cab::kFaces];
   const int cabCount = CabTick(session, info->displayTime, cabQuads);
   const Pose D = Dcopy();
   const bool correct = !isIdentity(D);
   if (!panel && !handViz && !ptActive && crossCount == 0 && (info->layerCount == 0 || !correct))
      return next_xrEndFrame(session, info);

   // Submitted poses are expressed in the corrected space: convert them back to raw (inverse(D) * pose)
   const Pose iD = inverse(D);
   std::vector<const XrCompositionLayerBaseHeader*> layers(info->layers, info->layers + info->layerCount);
   std::vector<XrCompositionLayerProjection> projs;
   std::vector<std::vector<XrCompositionLayerProjectionView>> projViews;
   std::vector<XrCompositionLayerQuad> quads;
   projs.reserve(info->layerCount);
   projViews.reserve(info->layerCount);
   quads.reserve(info->layerCount);
   for (uint32_t i = 0; i < info->layerCount; i++)
   {
      const XrCompositionLayerBaseHeader* l = info->layers[i];
      if (!correct || !l || !IsCorrected(l->space))
         continue;
      if (l->type == XR_TYPE_COMPOSITION_LAYER_PROJECTION)
      {
         const XrCompositionLayerProjection* p = (const XrCompositionLayerProjection*)l;
         projs.push_back(*p);
         projViews.emplace_back(p->views, p->views + p->viewCount);
         for (auto& v : projViews.back())
            v.pose = toXr(compose(iD, fromXr(v.pose)));
         projs.back().views = projViews.back().data();
         layers[i] = (const XrCompositionLayerBaseHeader*)&projs.back();
      }
      else if (l->type == XR_TYPE_COMPOSITION_LAYER_QUAD)
      {
         quads.push_back(*(const XrCompositionLayerQuad*)l);
         quads.back().pose = toXr(compose(iD, fromXr(quads.back().pose)));
         layers[i] = (const XrCompositionLayerBaseHeader*)&quads.back();
      }
   }
   XrCompositionLayerQuad panelLayer { XR_TYPE_COMPOSITION_LAYER_QUAD };
   if (panel)
   {
      panelLayer.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
      panelLayer.space = g_rawViewSpace;
      panelLayer.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
      panelLayer.subImage.swapchain = g_panelSwapchain;
      panelLayer.subImage.imageRect = { { 0, 0 }, { kPanelW, g_panelUsedH } };
      // upper right of the view, turned towards the eye
      // players see only notices: centred, a bit below the view direction
      const bool simple = g_cfg.debug <= 0;
      const float px = simple ? 0.f : 0.30f, py = simple ? -0.10f : 0.17f, pz = -0.95f, width = simple ? 0.55f : 0.40f;
      const float yaw = -std::atan2(px, -pz), pitch = std::atan2(py, std::sqrt(px * px + pz * pz));
      const Quat q = qmul(yawQuat(yaw), Quat { std::sin(pitch * 0.5f), 0.f, 0.f, std::cos(pitch * 0.5f) });
      panelLayer.pose = { { q.x, q.y, q.z, q.w }, { px, py, pz } };
      panelLayer.size = { width, width * g_panelUsedH / kPanelW };
      layers.push_back((const XrCompositionLayerBaseHeader*)&panelLayer);
   }
   if (ptActive)
      layers.push_back((const XrCompositionLayerBaseHeader*)&ptLayer);
   for (int i = 0; i < cabCount; i++)
      layers.push_back((const XrCompositionLayerBaseHeader*)&cabQuads[i]);
   for (int i = 0; i < crossCount; i++)
      layers.push_back((const XrCompositionLayerBaseHeader*)&crossQuads[i]);
   if (panel && (ptActive || crossCount > 0 || cabCount > 0))
   {
      // keep the info panel on top
      auto it = std::find(layers.begin(), layers.end(), (const XrCompositionLayerBaseHeader*)&panelLayer);
      if (it != layers.end())
      {
         layers.erase(it);
         layers.push_back((const XrCompositionLayerBaseHeader*)&panelLayer);
      }
   }
   XrCompositionLayerQuad handLayer[2] = { { XR_TYPE_COMPOSITION_LAYER_QUAD }, { XR_TYPE_COMPOSITION_LAYER_QUAD } };
   if (handViz)
      for (int h = 0; h < 2; h++)
      {
         if (!g_handVizValid[h])
            continue;
         handLayer[h].layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
         handLayer[h].space = g_rawViewSpace;
         handLayer[h].eyeVisibility = XR_EYE_VISIBILITY_BOTH;
         handLayer[h].subImage.swapchain = g_handSwapchain;
         handLayer[h].subImage.imageRect = { { h * kHandTex, 0 }, { kHandTex, kHandTex } };
         handLayer[h].pose = g_handVizPose[h];
         handLayer[h].size = { kHandQuad, kHandQuad };
         layers.insert(layers.end() - (panel ? 1 : 0), (const XrCompositionLayerBaseHeader*)&handLayer[h]); // below the panel
      }
   // never exceed the runtime's layer limit (the whole frame would be rejected): drop our extras, least important first
   const size_t maxLayers = MaxLayers();
   auto drop = [&](const XrCompositionLayerQuad* q)
   {
      if (layers.size() > maxLayers)
         layers.erase(std::remove(layers.begin(), layers.end(), (const XrCompositionLayerBaseHeader*)q), layers.end());
   };
   for (int h = 0; h < 2; h++)
      drop(&handLayer[h]);
   for (int i = 0; i < crossCount; i++)
      drop(&crossQuads[i]);
   for (int i = 0; i < cabCount; i++)
      drop(&cabQuads[i]);
   XrFrameEndInfo copy = *info;
   copy.layers = layers.data();
   copy.layerCount = (uint32_t)layers.size();
   return next_xrEndFrame(session, &copy);
}

static XrResult XRAPI_CALL Hook_xrPollEvent(XrInstance instance, XrEventDataBuffer* event)
{
   const XrResult r = next_xrPollEvent(instance, event);
   if (r != XR_SUCCESS || !event)
      return r;
   bool back = false;
   if (event->type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED)
   {
      const XrSessionState state = ((const XrEventDataSessionStateChanged*)event)->state;
      Log("Session state %d", (int)state);
      if (state == XR_SESSION_STATE_FOCUSED)
      {
         back = g_wasFocused && g_headsetAway;
         g_wasFocused = true;
         g_headsetAway = false;
      }
      else if (g_wasFocused)
      {
         g_headsetAway = true;
         g_trackingResetAt = Now();
      }
   }
   else if (event->type == XR_TYPE_EVENT_DATA_USER_PRESENCE_CHANGED_EXT)
   {
      const bool present = ((const XrEventDataUserPresenceChangedEXT*)event)->isUserPresent == XR_TRUE;
      Log("Headset %s", present ? "worn" : "taken off");
      back = present && g_headsetAway;
      g_headsetAway = !present;
   }
   else if (event->type == XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING)
   {
      Log("The runtime moved its reference space");
      back = true;
   }
   if (back)
      g_resumeRequest = true;
   return r;
}

static XrResult XRAPI_CALL Hook_xrDestroyInstance(XrInstance instance)
{
   const XrResult r = next_xrDestroyInstance(instance);
   std::lock_guard lock(g_mutex);
   g_corrected.clear();
   g_appSpaceType = XR_REFERENCE_SPACE_TYPE_MAX_ENUM;
   CtInstanceEnd();
   g_instance = XR_NULL_HANDLE;
   return r;
}

static XrResult XRAPI_CALL Layer_xrGetInstanceProcAddr(XrInstance instance, const char* name, PFN_xrVoidFunction* function)
{
   if (!next_xrGetInstanceProcAddr)
      return XR_ERROR_FUNCTION_UNSUPPORTED;
   const XrResult r = next_xrGetInstanceProcAddr(instance, name, function);
   if (!g_active || XR_FAILED(r) || !name)
      return r;
#define HOOK(fn)                                                                                                                                     \
   if (strcmp(name, #fn) == 0)                                                                                                                       \
   {                                                                                                                                                 \
      next_##fn = (PFN_##fn)*function;                                                                                                               \
      *function = (PFN_xrVoidFunction)Hook_##fn;                                                                                                     \
      return r;                                                                                                                                      \
   }
   HOOK(xrDestroyInstance)
   HOOK(xrGetSystem)
   HOOK(xrCreateSession)
   HOOK(xrDestroySession)
   HOOK(xrCreateReferenceSpace)
   HOOK(xrDestroySpace)
   HOOK(xrLocateViews)
   HOOK(xrLocateSpace)
   HOOK(xrEndFrame)
   HOOK(xrPollEvent)
   if (CtWanted())
   {
      HOOK(xrSuggestInteractionProfileBindings)
      HOOK(xrAttachSessionActionSets)
      HOOK(xrSyncActions)
   }
#undef HOOK
   return r;
}

template <typename T> static bool GetFn(XrInstance inst, const char* name, T& fn)
{
   fn = nullptr;
   return XR_SUCCEEDED(next_xrGetInstanceProcAddr(inst, name, (PFN_xrVoidFunction*)&fn)) && fn;
}

static XrResult XRAPI_CALL Layer_xrCreateApiLayerInstance(const XrInstanceCreateInfo* info, const XrApiLayerCreateInfo* layerInfo, XrInstance* instance)
{
   if (!layerInfo || !layerInfo->nextInfo)
      return XR_ERROR_INITIALIZATION_FAILED;
   next_xrGetInstanceProcAddr = layerInfo->nextInfo->nextGetInstanceProcAddr;

   XrApiLayerCreateInfo nextLayerInfo = *layerInfo;
   nextLayerInfo.nextInfo = layerInfo->nextInfo->next;

   if (!g_active)
      return layerInfo->nextInfo->nextCreateApiLayerInstance(info, &nextLayerInfo, instance);

   // Which extensions does the runtime offer?
   std::vector<std::string> available;
   PFN_xrEnumerateInstanceExtensionProperties enumExt = nullptr;
   if (XR_SUCCEEDED(next_xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrEnumerateInstanceExtensionProperties", (PFN_xrVoidFunction*)&enumExt)) && enumExt)
   {
      uint32_t n = 0;
      if (XR_SUCCEEDED(enumExt(nullptr, 0, &n, nullptr)) && n > 0)
      {
         std::vector<XrExtensionProperties> props(n, { XR_TYPE_EXTENSION_PROPERTIES });
         if (XR_SUCCEEDED(enumExt(nullptr, n, &n, props.data())))
            for (const auto& p : props)
               available.push_back(p.extensionName);
      }
   }
   auto isAvailable = [&](const char* e) {
      for (const auto& a : available)
         if (a == e)
            return true;
      return false;
   };

   // Add the extensions we need (when offered and not already requested by the app)
   std::vector<const char*> exts(info->enabledExtensionNames, info->enabledExtensionNames + info->enabledExtensionCount);
   auto isRequested = [&](const char* e) {
      for (const char* x : exts)
         if (strcmp(x, e) == 0)
            return true;
      return false;
   };
   std::vector<const char*> wanted;
   if (UseHands())
      wanted.push_back(XR_EXT_HAND_TRACKING_EXTENSION_NAME);
   const bool markersOffered = isAvailable(XR_EXT_FUTURE_EXTENSION_NAME) && isAvailable(XR_EXT_SPATIAL_ENTITY_EXTENSION_NAME)
      && isAvailable(XR_EXT_SPATIAL_MARKER_TRACKING_EXTENSION_NAME);
   if (UseMarkers() && markersOffered)
      for (const char* e : { XR_EXT_FUTURE_EXTENSION_NAME, XR_EXT_SPATIAL_ENTITY_EXTENSION_NAME, XR_EXT_SPATIAL_MARKER_TRACKING_EXTENSION_NAME })
         wanted.push_back(e);
   if (g_cfg.checkKey > 0 && isAvailable(XR_FB_PASSTHROUGH_EXTENSION_NAME) && isAvailable(XR_FB_TRIANGLE_MESH_EXTENSION_NAME))
   {
      wanted.push_back(XR_FB_PASSTHROUGH_EXTENSION_NAME);
      wanted.push_back(XR_FB_TRIANGLE_MESH_EXTENSION_NAME);
   }
   if (g_cfg.realignOnResume)
      wanted.push_back(XR_EXT_USER_PRESENCE_EXTENSION_NAME); // only enabled when offered
   const size_t appCount = exts.size();
   for (const char* e : wanted)
      if (!isRequested(e) && isAvailable(e))
         exts.push_back(e);

   XrInstanceCreateInfo ci = *info;
   ci.enabledExtensionNames = exts.data();
   ci.enabledExtensionCount = (uint32_t)exts.size();
   XrResult r = layerInfo->nextInfo->nextCreateApiLayerInstance(&ci, &nextLayerInfo, instance);
   if (XR_FAILED(r) && exts.size() > appCount)
   {
      Log("Instance creation with extra extensions failed (%d), retrying without", (int)r);
      exts.resize(appCount);
      r = layerInfo->nextInfo->nextCreateApiLayerInstance(info, &nextLayerInfo, instance);
   }
   if (XR_FAILED(r))
      return r;
   g_instance = *instance;
   auto enabled = [&](const char* e) {
      for (const char* x : exts)
         if (strcmp(x, e) == 0)
            return true;
      return false;
   };

   g_handExtEnabled = enabled(XR_EXT_HAND_TRACKING_EXTENSION_NAME) && GetFn(*instance, "xrCreateHandTrackerEXT", next_xrCreateHandTrackerEXT)
      && GetFn(*instance, "xrDestroyHandTrackerEXT", next_xrDestroyHandTrackerEXT) && GetFn(*instance, "xrLocateHandJointsEXT", next_xrLocateHandJointsEXT);
   g_markerExtEnabled = enabled(XR_EXT_SPATIAL_MARKER_TRACKING_EXTENSION_NAME) && enabled(XR_EXT_FUTURE_EXTENSION_NAME)
      && GetFn(*instance, "xrPollFutureEXT", next_xrPollFutureEXT)
      && GetFn(*instance, "xrEnumerateSpatialCapabilitiesEXT", next_xrEnumerateSpatialCapabilitiesEXT)
      && GetFn(*instance, "xrEnumerateSpatialCapabilityFeaturesEXT", next_xrEnumerateSpatialCapabilityFeaturesEXT)
      && GetFn(*instance, "xrCreateSpatialContextAsyncEXT", next_xrCreateSpatialContextAsyncEXT)
      && GetFn(*instance, "xrCreateSpatialContextCompleteEXT", next_xrCreateSpatialContextCompleteEXT)
      && GetFn(*instance, "xrDestroySpatialContextEXT", next_xrDestroySpatialContextEXT)
      && GetFn(*instance, "xrCreateSpatialDiscoverySnapshotAsyncEXT", next_xrCreateSpatialDiscoverySnapshotAsyncEXT)
      && GetFn(*instance, "xrCreateSpatialDiscoverySnapshotCompleteEXT", next_xrCreateSpatialDiscoverySnapshotCompleteEXT)
      && GetFn(*instance, "xrQuerySpatialComponentDataEXT", next_xrQuerySpatialComponentDataEXT)
      && GetFn(*instance, "xrDestroySpatialSnapshotEXT", next_xrDestroySpatialSnapshotEXT)
      && GetFn(*instance, "xrGetSpatialBufferStringEXT", next_xrGetSpatialBufferStringEXT);

   g_ptExtEnabled = enabled(XR_FB_PASSTHROUGH_EXTENSION_NAME) && enabled(XR_FB_TRIANGLE_MESH_EXTENSION_NAME)
      && GetFn(*instance, "xrCreatePassthroughFB", pt_xrCreatePassthroughFB) && GetFn(*instance, "xrDestroyPassthroughFB", pt_xrDestroyPassthroughFB)
      && GetFn(*instance, "xrPassthroughStartFB", pt_xrPassthroughStartFB) && GetFn(*instance, "xrPassthroughPauseFB", pt_xrPassthroughPauseFB)
      && GetFn(*instance, "xrCreatePassthroughLayerFB", pt_xrCreatePassthroughLayerFB) && GetFn(*instance, "xrDestroyPassthroughLayerFB", pt_xrDestroyPassthroughLayerFB)
      && GetFn(*instance, "xrPassthroughLayerResumeFB", pt_xrPassthroughLayerResumeFB) && GetFn(*instance, "xrPassthroughLayerPauseFB", pt_xrPassthroughLayerPauseFB)
      && GetFn(*instance, "xrCreateTriangleMeshFB", pt_xrCreateTriangleMeshFB) && GetFn(*instance, "xrDestroyTriangleMeshFB", pt_xrDestroyTriangleMeshFB)
      && GetFn(*instance, "xrCreateGeometryInstanceFB", pt_xrCreateGeometryInstanceFB) && GetFn(*instance, "xrDestroyGeometryInstanceFB", pt_xrDestroyGeometryInstanceFB)
      && GetFn(*instance, "xrGeometryInstanceSetTransformFB", pt_xrGeometryInstanceSetTransformFB);
   Log("Passthrough check windows: %s", g_ptExtEnabled ? "available" : (isAvailable(XR_FB_PASSTHROUGH_EXTENSION_NAME) ? "not enabled" : "not offered by runtime"));

   // Make sure our own calls never depend on the app fetching these first
   GetFn(*instance, "xrCreateReferenceSpace", next_xrCreateReferenceSpace);
   GetFn(*instance, "xrDestroySpace", next_xrDestroySpace);
   GetFn(*instance, "xrEnumerateSwapchainFormats", next_xrEnumerateSwapchainFormats);
   GetFn(*instance, "xrCreateSwapchain", next_xrCreateSwapchain);
   GetFn(*instance, "xrDestroySwapchain", next_xrDestroySwapchain);
   GetFn(*instance, "xrEnumerateSwapchainImages", next_xrEnumerateSwapchainImages);
   GetFn(*instance, "xrAcquireSwapchainImage", next_xrAcquireSwapchainImage);
   GetFn(*instance, "xrWaitSwapchainImage", next_xrWaitSwapchainImage);
   GetFn(*instance, "xrReleaseSwapchainImage", next_xrReleaseSwapchainImage);

   static const char* modeNames[] = { "hands", "markers", "auto", "controller" };
   Log("Instance created; mode %s; hand tracking %s; marker tracking %s; key=0x%X joystick=%d button=%d", modeNames[(int)g_cfg.mode],
      g_handExtEnabled ? "ENABLED" : "not available", g_markerExtEnabled ? "ENABLED" : (markersOffered ? "not enabled" : "not offered by runtime"), g_cfg.key,
      g_cfg.joyId, g_cfg.joyButton);
   return r;
}

extern "C" __declspec(dllexport) XrResult XRAPI_CALL xrNegotiateLoaderApiLayerInterface(
   const XrNegotiateLoaderInfo* loaderInfo, const char* layerName, XrNegotiateApiLayerRequest* req)
{
   (void)layerName;
   if (!loaderInfo || !req || loaderInfo->structType != XR_LOADER_INTERFACE_STRUCT_LOADER_INFO
      || req->structType != XR_LOADER_INTERFACE_STRUCT_API_LAYER_REQUEST || loaderInfo->minInterfaceVersion > XR_CURRENT_LOADER_API_LAYER_VERSION
      || loaderInfo->maxInterfaceVersion < XR_CURRENT_LOADER_API_LAYER_VERSION)
      return XR_ERROR_INITIALIZATION_FAILED;
   req->layerInterfaceVersion = XR_CURRENT_LOADER_API_LAYER_VERSION;
   req->layerApiVersion = XR_CURRENT_API_VERSION;
   req->getInstanceProcAddr = Layer_xrGetInstanceProcAddr;
   req->createApiLayerInstance = Layer_xrCreateApiLayerInstance;
   return XR_SUCCESS;
}

BOOL WINAPI DllMain(HINSTANCE hinst, DWORD reason, LPVOID)
{
   if (reason == DLL_PROCESS_ATTACH)
   {
      char path[MAX_PATH];
      GetModuleFileNameA(hinst, path, MAX_PATH);
      g_dir = path;
      g_dir = g_dir.substr(0, g_dir.find_last_of("\\/") + 1);
      LoadConfig();

      char exe[MAX_PATH];
      GetModuleFileNameA(nullptr, exe, MAX_PATH);
      std::string exeName = exe;
      exeName = lower(exeName.substr(exeName.find_last_of("\\/") + 1));
      g_active = exeName.rfind(g_cfg.process, 0) == 0;
      if (g_active)
      {
         Log("---- CabAlign loaded into %s", exe);
         LoadState();
      }
   }
   return TRUE;
}
