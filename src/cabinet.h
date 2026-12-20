// CabAlign - Copyright (c) 2026 Dennis Panzner (denvis). MIT License, see LICENSE.
// Wireframe of the real cabinet front. Pure geometry (no OpenXR), so it can be tested on its own.
// Coordinates are the learned lockbar frame in meters: origin = middle of the lockbar's top front edge,
// x = to the right, y = up, z = towards the player.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

namespace cab
{
struct Dim // all in cm
{
   float width = 60.f;           // lockbar / cabinet width
   float lockbarDepth = 7.f;     // front edge to back edge, along the slope (the lockbar is tilted like the rails)
   float lockbarHeight = 3.f;    // height of the lockbar's front face
   float frontHeight = 25.f;     // front panel below the lockbar, 0 = not drawn
   float frontSetback = 1.f;     // front panel behind the lockbar front edge
   float railLength = 30.f;      // side rails behind the lockbar (along the rail), 0 = not drawn
   float railAngle = 15.5f;      // lockbar and rails rise towards the back by this angle (degrees)
   float railWidth = 2.f;        // each rail is drawn as two parallel lines this far apart (outer edge = cabinet width)
   float flipperBack = 12.f;     // flipper button center behind the front edge
   float flipperDown = 8.f;      // ... and below the lockbar top, 0 = not drawn
   float startRight = -22.f;     // start button, from the middle (negative = left)
   float startDown = 10.f;       // ... below the lockbar top, 0 = not drawn
   float plungerRight = 22.f;
   float plungerDown = 10.f;     // 0 = not drawn
   float button = 4.f;           // button diameter
   float line = 0.3f;            // line width
};

struct P3 { float x, y, z; };
enum FaceId { Top, Front, Left, Right, Rails, kFaces }; // Rails: tilted plane holding both side rails
enum Color { Lockbar, Rail, Body, Button };

// a line segment in face coordinates (meters from the face center, a = along u, b = along v)
struct Line { float a0, b0, a1, b1; Color color; };

struct Face
{
   bool used = false;
   P3 center { 0, 0, 0 }, u { 1, 0, 0 }, v { 0, 1, 0 }, n { 0, 0, 1 }; // n = u x v, the visible side
   float w = 0, h = 0;                                                 // quad size in meters
   std::vector<Line> lines;
};

struct Window { P3 center; FaceId face; }; // passthrough window around a button

inline float Dot(P3 a, P3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }

struct Model
{
   Face face[kFaces];
   std::vector<Window> windows;
};

// flip[f]: the viewer is on the other side of face f, so show it from there
inline Model Build(const Dim& d, const bool flip[kFaces])
{
   struct Seg { P3 a, b; Color color; };
   std::vector<Seg> segs[kFaces];
   Model m;
   const float hw = d.width / 200.f, depth = d.lockbarDepth / 100.f, lh = d.lockbarHeight / 100.f;
   const float fh = d.frontHeight / 100.f, sb = d.frontSetback / 100.f, r = d.button / 200.f;

   auto line = [&](FaceId f, P3 a, P3 b, Color c) { segs[f].push_back({ a, b, c }); };
   auto rect = [&](FaceId f, P3 a, P3 b, P3 c, P3 e, Color col)
   {
      line(f, a, b, col);
      line(f, b, c, col);
      line(f, c, e, col);
      line(f, e, a, col);
   };
   // circle with a small center cross in the plane spanned by the face's axes
   auto button = [&](FaceId f, P3 c)
   {
      const bool side = f == Left || f == Right;
      auto at = [&](float a, float b) { return side ? P3 { c.x, c.y + b, c.z + a } : P3 { c.x + a, c.y + b, c.z }; };
      constexpr int n = 24;
      for (int i = 0; i < n; i++)
      {
         const float p = 6.2831853f * i / n, q = 6.2831853f * (i + 1) / n;
         line(f, at(r * std::cos(p), r * std::sin(p)), at(r * std::cos(q), r * std::sin(q)), Button);
      }
      line(f, at(-r * 0.5f, 0), at(r * 0.5f, 0), Button);
      line(f, at(0, -r * 0.5f), at(0, r * 0.5f), Button);
      m.windows.push_back({ c, f });
   };

   // lockbar and side rails lie in one plane through the front top edge, rising towards the back by railAngle
   const float ra = d.railAngle / 57.2957795f, rs = std::sin(ra), rc = std::cos(ra);
   const float backY = depth * rs, backZ = -depth * rc; // the lockbar's back edge
   rect(Top, { -hw, 0, 0 }, { hw, 0, 0 }, { hw, backY, backZ }, { -hw, backY, backZ }, Lockbar);
   line(Top, { 0, 0, 0 }, { 0, backY, backZ }, Lockbar); // middle mark

   if (d.frontHeight > 0.f)
      rect(Front, { -hw, -lh, -sb }, { hw, -lh, -sb }, { hw, -lh - fh, -sb }, { -hw, -lh - fh, -sb }, Body);
   if (d.startDown > 0.f)
      button(Front, { d.startRight / 100.f, -d.startDown / 100.f, -sb });
   if (d.plungerDown > 0.f)
      button(Front, { d.plungerRight / 100.f, -d.plungerDown / 100.f, -sb });

   for (FaceId f : { Left, Right })
   {
      const float x = f == Left ? -hw : hw;
      if (d.flipperDown > 0.f)
         button(f, { x, -d.flipperDown / 100.f, -d.flipperBack / 100.f });
   }

   // side rails: from the lockbar's back edge, two parallel lines each (outer and inner edge)
   if (d.railLength > 0.f)
   {
      const float len = d.railLength / 100.f, rw = std::clamp(d.railWidth / 100.f, 0.f, hw);
      for (float side : { -1.f, 1.f })
         for (float x : { side * hw, side * (hw - rw) })
         {
            line(Rails, { x, backY, backZ }, { x, backY + len * rs, backZ - len * rc }, Rail);
            if (rw <= 0.f)
               break;
         }
   }

   const P3 normals[kFaces] = { { 0, rc, rs }, { 0, 0, 1 }, { -1, 0, 0 }, { 1, 0, 0 }, { 0, rc, rs } };
   const P3 rights[kFaces] = { { 1, 0, 0 }, { 1, 0, 0 }, { 0, 0, 1 }, { 0, 0, -1 }, { 1, 0, 0 } };
   const P3 ups[kFaces] = { { 0, rs, -rc }, { 0, 1, 0 }, { 0, 1, 0 }, { 0, 1, 0 }, { 0, rs, -rc } };
   for (int i = 0; i < kFaces; i++)
   {
      Face& f = m.face[i];
      f.n = normals[i];
      f.u = rights[i];
      f.v = ups[i];
      if (flip[i])
      {
         f.n = { -f.n.x, -f.n.y, -f.n.z };
         f.u = { -f.u.x, -f.u.y, -f.u.z };
      }
      if (segs[i].empty())
         continue;
      float a0 = 1e9f, a1 = -1e9f, b0 = 1e9f, b1 = -1e9f;
      for (const Seg& s : segs[i])
         for (P3 p : { s.a, s.b })
         {
            a0 = std::min(a0, Dot(p, f.u));
            a1 = std::max(a1, Dot(p, f.u));
            b0 = std::min(b0, Dot(p, f.v));
            b1 = std::max(b1, Dot(p, f.v));
         }
      const float margin = 0.01f, ca = (a0 + a1) / 2, cb = (b0 + b1) / 2;
      f.w = a1 - a0 + 2 * margin;
      f.h = b1 - b0 + 2 * margin;
      // center: in-plane middle of the lines, out-of-plane position of the face
      const float off = Dot(segs[i][0].a, f.n);
      f.center = { f.u.x * ca + f.v.x * cb + f.n.x * off, f.u.y * ca + f.v.y * cb + f.n.y * off, f.u.z * ca + f.v.z * cb + f.n.z * off };
      for (const Seg& s : segs[i])
         f.lines.push_back({ Dot(s.a, f.u) - ca, Dot(s.a, f.v) - cb, Dot(s.b, f.u) - ca, Dot(s.b, f.v) - cb, s.color });
      f.used = true;
   }
   return m;
}

// where the viewer is: decides which side of every face has to be shown
inline void Sides(const Dim& d, P3 head, bool flip[kFaces])
{
   flip[Front] = head.z < -d.frontSetback / 100.f;
   flip[Left] = head.x > -d.width / 200.f;  // player between the sides looks at them from inside
   flip[Right] = head.x < d.width / 200.f;
   const float ra = d.railAngle / 57.2957795f; // below the plane of lockbar and rails: show them from underneath
   flip[Top] = flip[Rails] = head.y * std::cos(ra) + head.z * std::sin(ra) < 0.f;
}
}
