// Diagnostic only (ControllerTest=1): follow the left Touch controller lying on the cabinet and log how reliably
// and how steadily the runtime tracks it. Nothing is aligned with it.
// VPX attaches its own action sets (only possible once per session), so ours is added to VPX's calls.
// Included by cabalign.cpp after its state and helper functions.
#pragma once

static PFN_xrSuggestInteractionProfileBindings next_xrSuggestInteractionProfileBindings = nullptr;
static PFN_xrAttachSessionActionSets next_xrAttachSessionActionSets = nullptr;
static PFN_xrSyncActions next_xrSyncActions = nullptr;

static XrActionSet g_ctSet = XR_NULL_HANDLE;
static XrAction g_ctPose = XR_NULL_HANDLE;
static XrAction g_ctDet = XR_NULL_HANDLE; // the same, for a controller that was put down
static XrAction g_ctHaptic = XR_NULL_HANDLE; // a short buzz wakes a controller that went to sleep
// right controller: grab the wireframe (grip) or the table (trigger) while the check windows are on
static XrAction g_gzPose = XR_NULL_HANDLE, g_gzGrip = XR_NULL_HANDLE, g_gzTrig = XR_NULL_HANDLE, g_gzStick = XR_NULL_HANDLE,
                g_gzA = XR_NULL_HANDLE, g_gzB = XR_NULL_HANDLE, g_gzClick = XR_NULL_HANDLE;
static XrSpace g_gzSpace = XR_NULL_HANDLE;
static XrSpace g_ctDetSpace = XR_NULL_HANDLE;
static XrSpace g_ctSpace = XR_NULL_HANDLE;
static bool g_ctAttached = false, g_ctFailed = false;

template <typename T> static bool CtFn(const char* name, T& fn)
{
   return XR_SUCCEEDED(next_xrGetInstanceProcAddr(g_instance, name, (PFN_xrVoidFunction*)&fn)) && fn;
}

static bool CtCreateActions()
{
   if (g_ctPose != XR_NULL_HANDLE)
      return true;
   if (g_ctFailed || !CtWanted())
      return false;
   g_ctFailed = true;
   PFN_xrCreateActionSet createSet = nullptr;
   PFN_xrCreateAction createAction = nullptr;
   if (!CtFn("xrCreateActionSet", createSet) || !CtFn("xrCreateAction", createAction))
      return false;
   XrActionSetCreateInfo si { XR_TYPE_ACTION_SET_CREATE_INFO };
   strcpy(si.actionSetName, "cabalign_test");
   strcpy(si.localizedActionSetName, "CabAlign controller test");
   XrResult r = createSet(g_instance, &si, &g_ctSet);
   if (XR_SUCCEEDED(r))
   {
      XrActionCreateInfo ai { XR_TYPE_ACTION_CREATE_INFO };
      ai.actionType = XR_ACTION_TYPE_POSE_INPUT;
      strcpy(ai.actionName, "cabinet_controller");
      strcpy(ai.localizedActionName, "CabAlign cabinet controller");
      r = createAction(g_ctSet, &ai, &g_ctPose);
      if (XR_SUCCEEDED(r))
      {
         strcpy(ai.actionName, "put_down_controller");
         strcpy(ai.localizedActionName, "CabAlign put down controller");
         r = createAction(g_ctSet, &ai, &g_ctDet);
      }
      if (XR_SUCCEEDED(r))
      {
         ai.actionType = XR_ACTION_TYPE_VIBRATION_OUTPUT;
         strcpy(ai.actionName, "cabinet_controller_wake");
         strcpy(ai.localizedActionName, "CabAlign wake cabinet controller");
         if (XR_FAILED(createAction(g_ctSet, &ai, &g_ctHaptic)))
            g_ctHaptic = XR_NULL_HANDLE;
      }
      if (XR_SUCCEEDED(r))
      {
         auto make = [&](XrActionType type, const char* name, XrAction& a)
         {
            XrActionCreateInfo ci { XR_TYPE_ACTION_CREATE_INFO };
            ci.actionType = type;
            strcpy(ci.actionName, name);
            snprintf(ci.localizedActionName, sizeof(ci.localizedActionName), "CabAlign %s", name);
            if (XR_FAILED(createAction(g_ctSet, &ci, &a)))
               a = XR_NULL_HANDLE;
         };
         make(XR_ACTION_TYPE_POSE_INPUT, "adjust_hand", g_gzPose);
         make(XR_ACTION_TYPE_FLOAT_INPUT, "adjust_grab_model", g_gzGrip);
         make(XR_ACTION_TYPE_FLOAT_INPUT, "adjust_grab_table", g_gzTrig);
         make(XR_ACTION_TYPE_FLOAT_INPUT, "adjust_width", g_gzStick);
         make(XR_ACTION_TYPE_BOOLEAN_INPUT, "adjust_undo", g_gzA);
         make(XR_ACTION_TYPE_BOOLEAN_INPUT, "adjust_fine", g_gzB);
         make(XR_ACTION_TYPE_BOOLEAN_INPUT, "adjust_axis", g_gzClick);
      }
   }
   g_ctFailed = XR_FAILED(r);
   if (g_ctFailed)
      Log("Controller test: cannot create the action (%d)", (int)r);
   return !g_ctFailed;
}

static XrResult XRAPI_CALL Hook_xrSuggestInteractionProfileBindings(XrInstance instance, const XrInteractionProfileSuggestedBinding* s)
{
   PFN_xrStringToPath toPath = nullptr;
   PFN_xrPathToString toString = nullptr;
   if (s && CtCreateActions() && CtFn("xrStringToPath", toPath) && CtFn("xrPathToString", toString))
   {
      char profile[XR_MAX_PATH_LENGTH] = {};
      uint32_t n = 0;
      toString(instance, s->interactionProfile, sizeof(profile), &n, profile);
      XrPath grip = XR_NULL_PATH;
      if ((strstr(profile, "touch") || strstr(profile, "simple_controller"))
         && XR_SUCCEEDED(toPath(instance, "/user/hand/left/input/grip/pose", &grip)))
      {
         std::vector<XrActionSuggestedBinding> bindings(s->suggestedBindings, s->suggestedBindings + s->countSuggestedBindings);
         bindings.push_back({ g_ctPose, grip });
         if (strstr(profile, "touch"))
         {
            const std::pair<XrAction, const char*> right[] = { { g_gzPose, "/user/hand/right/input/grip/pose" },
               { g_gzGrip, "/user/hand/right/input/squeeze/value" }, { g_gzTrig, "/user/hand/right/input/trigger/value" },
               { g_gzStick, "/user/hand/right/input/thumbstick/x" }, { g_gzA, "/user/hand/right/input/a/click" },
               { g_gzB, "/user/hand/right/input/b/click" }, { g_gzClick, "/user/hand/right/input/thumbstick/click" } };
            for (const auto& [a, path] : right)
            {
               XrPath p = XR_NULL_PATH;
               if (a != XR_NULL_HANDLE && XR_SUCCEEDED(toPath(instance, path, &p)))
                  bindings.push_back({ a, p });
            }
         }
         XrPath haptic = XR_NULL_PATH;
         if (g_ctHaptic != XR_NULL_HANDLE && XR_SUCCEEDED(toPath(instance, "/user/hand/left/output/haptic", &haptic)))
         {
            bindings.push_back({ g_ctHaptic, haptic }); // dropped again below if the runtime refuses it
         }
         XrInteractionProfileSuggestedBinding copy = *s;
         XrPath det = XR_NULL_PATH;
         if (XR_SUCCEEDED(toPath(instance, "/user/detached_controller_meta/left/input/grip/pose", &det)))
            bindings.push_back({ g_ctDet, det });
         // with the put down path first; if the runtime refuses it, the normal one alone
         while (bindings.size() > s->countSuggestedBindings)
         {
            copy.suggestedBindings = bindings.data();
            copy.countSuggestedBindings = (uint32_t)bindings.size();
            const XrResult r = next_xrSuggestInteractionProfileBindings(instance, &copy);
            if (XR_SUCCEEDED(r))
               return r;
            bindings.pop_back();
         }
      }
   }
   return next_xrSuggestInteractionProfileBindings(instance, s); // unchanged call: VPX must never lose its bindings
}

static XrResult XRAPI_CALL Hook_xrAttachSessionActionSets(XrSession session, const XrSessionActionSetsAttachInfo* info)
{
   if (info && CtCreateActions())
   {
      std::vector<XrActionSet> sets(info->actionSets, info->actionSets + info->countActionSets);
      sets.push_back(g_ctSet);
      XrSessionActionSetsAttachInfo copy = *info;
      copy.actionSets = sets.data();
      copy.countActionSets = (uint32_t)sets.size();
      const XrResult r = next_xrAttachSessionActionSets(session, &copy);
      g_ctAttached = XR_SUCCEEDED(r);
      Log("Controller test: action set attached together with VPX's (%d)", (int)r);
      if (g_ctAttached)
         return r;
   }
   return next_xrAttachSessionActionSets(session, info);
}

static XrResult XRAPI_CALL Hook_xrSyncActions(XrSession session, const XrActionsSyncInfo* info)
{
   if (info && g_ctAttached)
   {
      std::vector<XrActiveActionSet> sets(info->activeActionSets, info->activeActionSets + info->countActiveActionSets);
      sets.push_back({ g_ctSet, XR_NULL_PATH });
      XrActionsSyncInfo copy = *info;
      copy.activeActionSets = sets.data();
      copy.countActiveActionSets = (uint32_t)sets.size();
      return next_xrSyncActions(session, &copy);
   }
   return next_xrSyncActions(session, info);
}

static void CtSessionEnd()
{
   if (g_ctSpace != XR_NULL_HANDLE)
      next_xrDestroySpace(g_ctSpace);
   g_ctSpace = XR_NULL_HANDLE;
   if (g_ctDetSpace != XR_NULL_HANDLE)
      next_xrDestroySpace(g_ctDetSpace);
   g_ctDetSpace = XR_NULL_HANDLE;
   g_ctAttached = false;
   g_ctLastAt = 0;
   if (g_gzSpace != XR_NULL_HANDLE)
      next_xrDestroySpace(g_gzSpace);
   g_gzSpace = XR_NULL_HANDLE;
}

// short buzz of the cabinet controller (to wake it up)
static void CtBuzz(XrSession session)
{
   static PFN_xrApplyHapticFeedback apply = nullptr;
   if (g_ctHaptic == XR_NULL_HANDLE || !g_ctAttached || (!apply && !CtFn("xrApplyHapticFeedback", apply)))
      return;
   XrHapticActionInfo hi { XR_TYPE_HAPTIC_ACTION_INFO };
   hi.action = g_ctHaptic;
   XrHapticVibration v { XR_TYPE_HAPTIC_VIBRATION };
   v.duration = 60000000; // 60 ms
   v.frequency = XR_FREQUENCY_UNSPECIFIED;
   v.amplitude = 0.5f;
   const XrResult r = apply(session, &hi, (const XrHapticBaseHeader*)&v);
   static int logged = 0;
   if (logged++ < 5)
      Log("Controller asleep: buzz to wake it (%d)", (int)r);
}

static void CtInstanceEnd()
{
   g_ctSet = XR_NULL_HANDLE; // destroyed with the instance
   g_ctPose = XR_NULL_HANDLE;
   g_ctDet = XR_NULL_HANDLE;
   g_ctHaptic = XR_NULL_HANDLE;
   g_gzPose = g_gzGrip = g_gzTrig = g_gzStick = g_gzA = g_gzB = g_gzClick = XR_NULL_HANDLE;
   g_ctFailed = false;
}

// the left controller, only when it is really tracked (position and orientation)
static bool CtLocate(XrTime time, Pose& out)
{
   if (g_ctSpace == XR_NULL_HANDLE || g_measureSpace == XR_NULL_HANDLE)
      return false;
   XrSpaceLocation loc { XR_TYPE_SPACE_LOCATION };
   const XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT
      | XR_SPACE_LOCATION_POSITION_TRACKED_BIT | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
   if (XR_FAILED(next_xrLocateSpace(g_ctSpace, g_measureSpace, time, &loc)) || (loc.locationFlags & need) != need)
      return false;
   out = fromXr(loc.pose);
   return true;
}

// the controller pose as a "left" and a "right" point, level, so it can be used like the two markers
static void CtSamples(XrTime time, std::vector<Vec3>& left, std::vector<Vec3>& right)
{
   Pose c;
   if (!CtLocate(time, c))
   {
      if (g_ctLastAt == 0 || g_ctLastAt < g_trackingResetAt)
         return;
      c = g_ctLast; // asleep: where it lay still the last time
   }
   // a fixed controller axis that is clearly not vertical gives the direction
   Vec3 a = qrot(c.q, { 1, 0, 0 });
   if (a.x * a.x + a.z * a.z < 0.25f)
      a = qrot(c.q, { 0, 0, 1 });
   const float n = std::sqrt(a.x * a.x + a.z * a.z);
   const Vec3 half = scale({ a.x / n, 0, a.z / n }, kCtWidth / 2);
   left.push_back(sub(c.p, half));
   right.push_back(add(c.p, half));
}

// ---- grabbing with the right controller (check windows on) ----
// grip: the wireframe follows the hand (moves and turns about the up axis), thumbstick left/right: width
// trigger: only the loaded table moves against the wireframe (lockbar mode); A: undo the last grab; B: fine / coarse
static void GzTick(XrSession session, double now, XrTime time)
{
   static PFN_xrGetActionStateFloat getF = nullptr;
   static PFN_xrGetActionStateBoolean getB = nullptr;
   static PFN_xrCreateActionSpace createSpace = nullptr;
   if (g_gzPose == XR_NULL_HANDLE || (!getF && !CtFn("xrGetActionStateFloat", getF)) || (!getB && !CtFn("xrGetActionStateBoolean", getB)))
      return;
   if (g_gzSpace == XR_NULL_HANDLE)
   {
      if (!createSpace && !CtFn("xrCreateActionSpace", createSpace))
         return;
      XrActionSpaceCreateInfo ci { XR_TYPE_ACTION_SPACE_CREATE_INFO };
      ci.action = g_gzPose;
      ci.poseInActionSpace = toXr(Pose {});
      if (XR_FAILED(createSpace(session, &ci, &g_gzSpace)))
      {
         g_gzSpace = XR_NULL_HANDLE;
         return;
      }
   }
   auto fval = [&](XrAction a)
   {
      XrActionStateGetInfo gi { XR_TYPE_ACTION_STATE_GET_INFO };
      gi.action = a;
      XrActionStateFloat st { XR_TYPE_ACTION_STATE_FLOAT };
      return (a != XR_NULL_HANDLE && XR_SUCCEEDED(getF(session, &gi, &st)) && st.isActive) ? st.currentState : 0.f;
   };
   auto pressed = [&](XrAction a)
   {
      XrActionStateGetInfo gi { XR_TYPE_ACTION_STATE_GET_INFO };
      gi.action = a;
      XrActionStateBoolean st { XR_TYPE_ACTION_STATE_BOOLEAN };
      return a != XR_NULL_HANDLE && XR_SUCCEEDED(getB(session, &gi, &st)) && st.isActive && st.currentState && st.changedSinceLastSync;
   };

   enum class Grab { None, Model, Table };
   static Grab grab = Grab::None;
   static Pose c0, bar0Raw, real0Raw, off0;
   static float adj0[4], width0 = 0, lastFrame = 0;
   static bool fine = true;
   struct Undo { bool valid = false; Grab what = Grab::None; float adj[4] = {}; float width = 0; TableOffset off; std::string table; };
   static Undo undo;
   static double lastT = 0;
   const float dt = lastT > 0 ? (float)std::min(0.1, now - lastT) : 0.f;
   lastT = now;
   (void)lastFrame;

   const float grip = fval(g_gzGrip), trig = fval(g_gzTrig);
   const bool tableOk = UseController() && g_cfg.fitLockbar && !g_table.empty() && g_ref[1].valid;
   Grab want = !g_checkOn ? Grab::None : grip > 0.7f ? Grab::Model : (trig > 0.7f && tableOk) ? Grab::Table : Grab::None;
   if (grab != Grab::None && want != grab && (grab == Grab::Model ? grip > 0.4f : trig > 0.4f))
      want = grab; // hysteresis: keep the grab until clearly released

   // stick press: free / only sideways / only up-down / only forward-back / only turning (axes of the cabinet)
   static int axis = 0;
   static const wchar_t* kAxisName[] = { L"FREI", L"nur SEITLICH (x)", L"nur HÖHE (y)", L"nur VOR/ZURÜCK (z)", L"nur DREHEN" };
   if (g_checkOn && pressed(g_gzClick))
   {
      axis = (axis + 1) % 5;
      Log("Grab axis: %d", axis);
      wchar_t b[80];
      swprintf(b, 80, L"Greifen: %ls", kAxisName[axis]);
      Notice(kCyan, 3, b);
   }
   if (g_checkOn && pressed(g_gzB))
   {
      fine = !fine;
      Notice(kCyan, 3, fine ? L"Greifen: FEIN (1:5)" : L"Greifen: GROB (1:1)");
   }
   if (g_checkOn && grab == Grab::None && pressed(g_gzA))
   {
      if (!undo.valid)
         Notice(kYellow, 3, L"Nichts zum Rückgängigmachen.");
      else if (undo.what == Grab::Model)
      {
         g_cfg.lbAdjRightCm = undo.adj[0];
         g_cfg.lbAdjUpCm = undo.adj[1];
         g_cfg.lbAdjTowardCm = undo.adj[2];
         g_cfg.lbAdjYawDeg = undo.adj[3];
         g_cfg.cabWidthCm = undo.width;
         SaveAdjust();
         undo.valid = false;
         Notice(kCyan, 3, L"Drahtmodell: letzter Schritt zurückgenommen.");
      }
      else
      {
         g_tableOff[undo.table] = undo.off;
         undo.valid = false;
         RefitNow();
         std::lock_guard lock(g_mutex);
         SaveState();
         Notice(kCyan, 3, L"Tisch: letzter Schritt zurückgenommen.");
      }
   }

   XrSpaceLocation loc { XR_TYPE_SPACE_LOCATION };
   const XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
   const bool located = XR_SUCCEEDED(next_xrLocateSpace(g_gzSpace, g_measureSpace, time, &loc)) && (loc.locationFlags & need) == need;
   const Pose c = located ? fromXr(loc.pose) : Pose {}; // raw (real world) space

   if (want != grab)
   {
      // end of a grab: save
      if (grab == Grab::Model)
         SaveAdjust();
      else if (grab == Grab::Table)
      {
         const TableOffset& o = g_tableOff[g_table];
         Log("Table offset saved for '%s' (grabbed): right %.1f up %.1f towards player %.1f cm, yaw %.1f deg", g_table.c_str(), o.right, o.up, o.toward, o.yaw);
         std::lock_guard lock(g_mutex);
         SaveState();
      }
      grab = Grab::None;
      // start of a grab
      Pose real;
      float rw;
      if (want != Grab::None && located && RealLockbarPose(real, rw))
      {
         const Pose Dinv = inverse(Dcopy());
         c0 = c;
         real0Raw = compose(Dinv, { yawQuat(quatYaw(real.q)), real.p });
         bar0Raw = real0Raw;
         adj0[0] = g_cfg.lbAdjRightCm;
         adj0[1] = g_cfg.lbAdjUpCm;
         adj0[2] = g_cfg.lbAdjTowardCm;
         adj0[3] = g_cfg.lbAdjYawDeg;
         if (g_cfg.cabWidthCm <= 0.f)
            g_cfg.cabWidthCm = g_cabWidthCm > 0.f ? g_cabWidthCm : 60.f;
         width0 = g_cfg.cabWidthCm;
         const TableOffset o = TableOffsetFor(g_table);
         off0 = { yawQuat(o.yaw / RAD2DEG), { o.right / 100.f, o.up / 100.f, o.toward / 100.f } };
         undo = { true, want, { adj0[0], adj0[1], adj0[2], adj0[3] }, width0, o, g_table };
         grab = want;
         Log("Grab started: %s (%s)", grab == Grab::Model ? "wireframe" : "table", fine ? "fine" : "coarse");
      }
   }
   if (grab == Grab::None || !located)
      return;

   // the hand movement since the grab started, as a level motion about the grab point, scaled down when fine
   const float f = fine ? 0.2f : 1.f;
   float dyaw = std::remainder(quatYaw(c.q) - quatYaw(c0.q), 6.2831853f) * f;
   Vec3 move = scale(sub(c.p, c0.p), f);
   Vec3 pivot = c0.p; // free: turns about the hand
   if (axis >= 1 && axis <= 3)
   {
      const Vec3 dir = qrot(real0Raw.q, axis == 1 ? Vec3 { 1, 0, 0 } : axis == 2 ? Vec3 { 0, 1, 0 } : Vec3 { 0, 0, 1 });
      move = scale(dir, move.x * dir.x + move.y * dir.y + move.z * dir.z);
      dyaw = 0;
   }
   else if (axis == 4)
   {
      move = {};
      pivot = (grab == Grab::Model ? bar0Raw : compose(real0Raw, off0)).p; // turns about the middle of the lockbar
   }
   const Quat R = yawQuat(dyaw);
   const Pose delta { R, sub(add(pivot, move), qrot(R, pivot)) }; // x -> pivot + move + R (x - pivot)

   if (grab == Grab::Model)
   {
      // new real lockbar (level) in app space -> fine tuning values relative to the learned lockbar
      const Pose barApp = compose(Dcopy(), compose(delta, bar0Raw));
      Pose base {};
      if (g_rlb.src >= 0)
         base = g_ref[g_rlb.src].A0;
      const Pose learned = compose(base, g_rlb.rel);
      const Vec3 local = qrot(inverse(learned).q, sub(barApp.p, learned.p));
      g_cfg.lbAdjRightCm = local.x * 100.f;
      g_cfg.lbAdjUpCm = local.y * 100.f;
      g_cfg.lbAdjTowardCm = local.z * 100.f;
      g_cfg.lbAdjYawDeg = adj0[3] + dyaw * RAD2DEG;
      // thumbstick: width
      const float stick = fval(g_gzStick);
      if (std::fabs(stick) > 0.3f)
         g_cfg.cabWidthCm = std::clamp(g_cfg.cabWidthCm + stick * (fine ? 2.f : 10.f) * dt, 20.f, 150.f);
   }
   else
   {
      // table lockbar = real * offset; the table moves with the hand against the (fixed) real lockbar
      const Pose off = compose(inverse(real0Raw), compose(delta, compose(real0Raw, off0)));
      TableOffset& o = g_tableOff[g_table];
      o = { off.p.x * 100.f, off.p.y * 100.f, off.p.z * 100.f, quatYaw(off.q) * RAD2DEG };
      RefitNow();
   }
   static double lastNote = 0;
   if (now - lastNote > 0.25)
   {
      lastNote = now;
      wchar_t b[200];
      if (grab == Grab::Model)
         swprintf(b, 200, L"Drahtmodell: rechts %.1f, hoch %.1f, zum Spieler %.1f cm, Drehung %.1f\u00b0, Breite %.1f cm", g_cfg.lbAdjRightCm,
            g_cfg.lbAdjUpCm, g_cfg.lbAdjTowardCm, g_cfg.lbAdjYawDeg, g_cfg.cabWidthCm);
      else
      {
         const TableOffset& o = g_tableOff[g_table];
         swprintf(b, 200, L"Tisch: rechts %.1f, hoch %.1f, zum Spieler %.1f cm, Drehung %.1f\u00b0", o.right, o.up, o.toward, o.yaw);
      }
      Notice(kCyan, 1, b);
   }
}

// once per frame; writes a summary every 2 seconds
static void CtTick(XrSession session, XrTime time, double now)
{
   if (!g_ctAttached || g_measureSpace == XR_NULL_HANDLE)
      return;
   static PFN_xrGetActionStatePose getState = nullptr;
   if (g_ctSpace == XR_NULL_HANDLE)
   {
      PFN_xrCreateActionSpace createSpace = nullptr;
      if (!CtFn("xrCreateActionSpace", createSpace) || !CtFn("xrGetActionStatePose", getState))
         return;
      XrActionSpaceCreateInfo ci { XR_TYPE_ACTION_SPACE_CREATE_INFO };
      ci.action = g_ctPose;
      ci.poseInActionSpace = toXr(Pose {});
      if (XR_FAILED(createSpace(session, &ci, &g_ctSpace)))
      {
         g_ctSpace = XR_NULL_HANDLE;
         return;
      }
      ci.action = g_ctDet;
      if (XR_FAILED(createSpace(session, &ci, &g_ctDetSpace)))
         g_ctDetSpace = XR_NULL_HANDLE;
   }

   GzTick(session, now, time);
   // remember where the controller lies while it lies still
   {
      static Pose prev;
      static bool prevOk = false;
      Pose c;
      const bool ok = CtLocate(time, c);
      if (ok && prevOk && len(sub(c.p, prev.p)) < 0.001f)
      {
         g_ctLast = c;
         g_ctLastAt = now;
      }
      prev = c;
      prevOk = ok;
   }
   if (!g_cfg.controllerTest)
   {
      // alignment only: note every change of what the runtime reports, to explain a failed alignment
      static int lastState = -1;
      static XrSpace stateFor = XR_NULL_HANDLE;
      XrActionStateGetInfo sgi { XR_TYPE_ACTION_STATE_GET_INFO };
      sgi.action = g_ctPose;
      XrActionStatePose st { XR_TYPE_ACTION_STATE_POSE };
      const XrResult rs = getState(session, &sgi, &st);
      XrSpaceLocation sl { XR_TYPE_SPACE_LOCATION };
      const XrResult rl = next_xrLocateSpace(g_ctSpace, g_measureSpace, time, &sl);
      const bool active = XR_SUCCEEDED(rs) && st.isActive;
      const int flags = XR_SUCCEEDED(rl) ? (int)sl.locationFlags : 0;
      const int state = (active ? 16 : 0) | flags;
      if (state != lastState || stateFor != g_ctSpace)
      {
         lastState = state;
         stateFor = g_ctSpace;
         Log("Controller: active %d, position %s%s, orientation %s%s (results %d/%d)", active ? 1 : 0,
            flags & XR_SPACE_LOCATION_POSITION_VALID_BIT ? "valid" : "INVALID", flags & XR_SPACE_LOCATION_POSITION_TRACKED_BIT ? " tracked" : " not tracked",
            flags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT ? "valid" : "INVALID",
            flags & XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT ? " tracked" : " not tracked", (int)rs, (int)rl);
      }
      return;
   }

   // ask the runtime to track hands and controllers at the same time (retried until it accepts, once per session)
   {
      static XrSpace doneFor = XR_NULL_HANDLE;
      static double nextTry = 0;
      static int tries = 0;
      PFN_xrResumeSimultaneousHandsAndControllersTrackingMETA resume = nullptr;
      if (doneFor != g_ctSpace && now >= nextTry && tries < 20 && CtFn("xrResumeSimultaneousHandsAndControllersTrackingMETA", resume))
      {
         XrSimultaneousHandsAndControllersTrackingResumeInfoMETA ri { XR_TYPE_SIMULTANEOUS_HANDS_AND_CONTROLLERS_TRACKING_RESUME_INFO_META };
         const XrResult r = resume(session, &ri);
         Log("Controller test: simultaneous hands and controllers requested (%d)", (int)r);
         nextTry = now + 3.0;
         tries++;
         if (XR_SUCCEEDED(r))
         {
            doneFor = g_ctSpace;
            tries = 0;
         }
      }
   }

   static std::vector<Pose> samples; // fully tracked frames of the current interval
   static int frames = 0, active = 0, hands = 0;
   static double since = 0, lostSince = 0;
   static bool wasTracked = false, haveRest = false;
   static Pose rest; // first calm pose of this session: later ones are compared with it
   static XrSpace restSpace = XR_NULL_HANDLE;
   if (restSpace != g_ctSpace) // new session
   {
      restSpace = g_ctSpace;
      haveRest = wasTracked = false;
      samples.clear();
      frames = active = hands = 0;
      since = now;
   }

   XrActionStateGetInfo gi { XR_TYPE_ACTION_STATE_GET_INFO };
   gi.action = g_ctDet;
   XrActionStatePose state { XR_TYPE_ACTION_STATE_POSE };
   // a put down controller has its own path; the normal left hand path may be nothing but the tracked hand
   const bool detached = g_ctDetSpace != XR_NULL_HANDLE && XR_SUCCEEDED(getState(session, &gi, &state)) && state.isActive;
   bool isActive = detached;
   if (!detached)
   {
      gi.action = g_ctPose;
      state = { XR_TYPE_ACTION_STATE_POSE };
      isActive = XR_SUCCEEDED(getState(session, &gi, &state)) && state.isActive;
   }
   XrSpaceLocation loc { XR_TYPE_SPACE_LOCATION };
   const XrSpaceLocationFlags need = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT
      | XR_SPACE_LOCATION_POSITION_TRACKED_BIT | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
   const bool tracked = isActive && XR_SUCCEEDED(next_xrLocateSpace(detached ? g_ctDetSpace : g_ctSpace, g_measureSpace, time, &loc)) && (loc.locationFlags & need) == need;
   frames++;
   active += isActive;
   if (tracked)
      samples.push_back(fromXr(loc.pose));
   if (g_handExtEnabled && !g_handsFailed)
   {
      EnsureHandTrackers(session);
      Vec3 tip;
      bool pointing;
      if (g_hands[0] != XR_NULL_HANDLE && (LocateHandPose(0, time, tip, pointing) || LocateHandPose(1, time, tip, pointing)))
         hands++;
   }

   if (tracked != wasTracked)
   {
      if (tracked)
      {
         Log("Controller test: TRACKED again%s", lostSince > 0 ? "" : " (first time)");
         Notice(kCyan, 3.0, L"Controller-Test: linker Controller wird erkannt.");
      }
      else
      {
         lostSince = now;
         Log("Controller test: LOST (active %d)", isActive ? 1 : 0);
         Notice(kYellow, 3.0, L"Controller-Test: linker Controller verloren.");
      }
      wasTracked = tracked;
   }

   static int detFrames = 0;
   static float palmDist = -1; // distance of the reported pose from the left palm: a few cm = it is the hand
   detFrames += detached;
   if (tracked && g_handExtEnabled && g_hands[0] != XR_NULL_HANDLE)
   {
      XrHandJointLocationEXT joints[XR_HAND_JOINT_COUNT_EXT];
      XrHandJointLocationsEXT locs { XR_TYPE_HAND_JOINT_LOCATIONS_EXT };
      locs.jointCount = XR_HAND_JOINT_COUNT_EXT;
      locs.jointLocations = joints;
      XrHandJointsLocateInfoEXT li { XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT };
      li.baseSpace = g_measureSpace;
      li.time = time;
      if (XR_SUCCEEDED(next_xrLocateHandJointsEXT(g_hands[0], &li, &locs)) && locs.isActive)
         palmDist = len(sub(fromXr(joints[XR_HAND_JOINT_PALM_EXT].pose).p, fromXr(loc.pose).p));
   }

   if (now - since < 2.0)
      return;
   Log("Controller test: source %s (%d frames put down), distance to left palm %.0f cm", detFrames > 0 ? "PUT DOWN controller" : "left hand path",
      detFrames, palmDist < 0 ? -1.f : palmDist * 100.f);
   detFrames = 0;
   palmDist = -1;
   if (samples.empty())
      Log("Controller test: %d frames, active %d, tracked 0, hands seen %d", frames, active, hands);
   else
   {
      Vec3 mean {};
      for (const Pose& s : samples)
         mean = add(mean, s.p);
      mean = scale(mean, 1.f / samples.size());
      float jitter = 0, turn = 0;
      for (const Pose& s : samples)
      {
         jitter = std::max(jitter, len(sub(s.p, mean)));
         const Quat d = qmul(s.q, qconj(samples.front().q));
         turn = std::max(turn, 2.f * std::acos(std::min(1.f, std::fabs(d.w))) * RAD2DEG);
      }
      const bool calm = jitter < 0.003f && turn < 0.5f;
      if (calm && !haveRest)
      {
         haveRest = true;
         rest = { samples.front().q, mean };
         Log("Controller test: resting pose taken");
         Notice(kGreen, 6.0, L"Controller-Test: Ruhelage gemerkt. Jetzt liegen lassen.");
      }
      float driftMm = -1, driftDeg = -1;
      if (haveRest)
      {
         const Quat d = qmul(samples.front().q, qconj(rest.q));
         driftMm = len(sub(mean, rest.p)) * 1000.f;
         driftDeg = 2.f * std::acos(std::min(1.f, std::fabs(d.w))) * RAD2DEG;
      }
      Log("Controller test: %d frames, active %d, tracked %zu, pos %.3f %.3f %.3f, jitter %.1f mm %.2f deg, vs resting pose %.1f mm %.2f deg, hands seen %d",
         frames, active, samples.size(), mean.x, mean.y, mean.z, jitter * 1000.f, turn, driftMm, driftDeg, hands);
   }
   samples.clear();
   frames = active = hands = 0;
   since = now;
}
