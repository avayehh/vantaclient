// SPDX-License-Identifier: GPL-3.0-or-later
// Cape movement. No game or Windows code here, so it is tested on its own (tests/native).
// Units are blocks and seconds. Yaw is Minecraft's: degrees, 0 faces +Z.
#pragma once
#include <algorithm>
#include <cmath>

namespace vareon::cape {
struct Vec { float x = 0, y = 0, z = 0; };
inline Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec operator-(Vec a, Vec b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec operator*(Vec a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float Dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline float Length(Vec a) { return std::sqrt(Dot(a, a)); }
inline Vec Unit(Vec a, Vec otherwise) { float n = Length(a); return n > 1e-5f ? a * (1 / n) : otherwise; }
inline Vec Cross(Vec a, Vec b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

constexpr float Pixel = 0.9375f / 16;   // one skin pixel on the player model
constexpr float EyeHeight = 1.62f;
constexpr int Segments = 16;            // one per texture row
constexpr float SegmentLength = Pixel;
constexpr float Width = 10 * Pixel;
constexpr float Step = 1.0f / 60;

// prone is swimming or crawling; pitch is where a swimmer looks, degrees, positive downwards
struct Wearer { Vec feet; float yaw = 0; bool sneaking = false, prone = false; float pitch = 0; };

// The cape's centre line, shoulders first, plus the direction its width runs in at each point
struct Shape { Vec point[Segments + 1]; Vec across[Segments + 1]; Vec back; };

inline Vec Forward(float yaw) { float r = yaw * 0.01745329f; return {-std::sin(r), 0, std::cos(r)}; }
inline Vec Right(float yaw) { float r = yaw * 0.01745329f; return {-std::cos(r), 0, -std::sin(r)}; }

// Where the cape hangs from, which way the back runs from there, and which way is away from it.
// The figures are the player's sneak, swim and crawl animations from Mojang's bedrock-samples.
struct Body { Vec top, down, out; };
inline Body Pose(const Wearer& w) {
    Vec back = Forward(w.yaw) * -1, up{0, 1, 0};
    auto place = [&](float y, float behind) { return w.feet + up * (y * Pixel) + back * (behind * Pixel); };
    if (w.prone) { // the whole model tips forward and is pushed back and up
        float look = std::clamp(w.pitch, -90.0f, 90.0f) * 0.01745329f, lean = 1.57079633f + look;
        float c = std::cos(lean), s = std::sin(lean);
        return {place(24 * c + 2.5f * s + 17 * std::sin(look) + 5, 2.5f * c - 24 * s + 17 * std::cos(look)),
            back * s - up * c, back * c + up * s};
    }
    if (w.sneaking) { // 28 degrees forward, hips pushed back
        const float c = 0.882948f, s = 0.469472f;
        return {place(21.84f, 0.88f), back * s - up * c, back * c + up * s};
    }
    return {place(24, 2.5f), up * -1, back};
}
inline Vec Anchor(const Wearer& w) { return Pose(w).top; }

// Minecraft's own cape: a flat sheet that swings towards where you have just been
class Classic {
    Vec chase_; bool started_ = false; float walked_ = 0, bob_ = 0; Vec last_;
public:
    void Reset() { started_ = false; }
    Shape Update(const Wearer& w, float seconds) {
        Vec d = chase_ - w.feet;
        if (!started_ || Dot(d, d) > 100) { chase_ = w.feet; last_ = w.feet; started_ = true; bob_ = walked_ = 0; }
        seconds = (std::min)((std::max)(seconds, 0.0f), 0.1f);
        // the game closes a quarter of the gap every tick
        chase_ = chase_ + (w.feet - chase_) * (1 - std::pow(0.75f, seconds * 20));
        d = chase_ - w.feet;
        Vec moved = w.feet - last_; last_ = w.feet; moved.y = 0;
        float speed = seconds > 0 ? (std::min)(Length(moved) / seconds, 8.0f) : 0;
        walked_ += speed * seconds;
        bob_ += ((std::min)(speed / 4.3f, 1.0f) * 0.1f - bob_) * (std::min)(seconds * 8, 1.0f);
        Vec f = Forward(w.yaw), r = Right(w.yaw);
        float lift = std::clamp(d.y * 10, -6.0f, 32.0f);
        float trail = std::clamp(-Dot(d, f) * 100, 0.0f, 150.0f);
        float sway = std::clamp(Dot(d, r) * 100, -20.0f, 20.0f);
        // the swing is measured from the back itself, so it follows a sneaking or swimming body
        float angle = 6 + trail / 2 + lift + std::sin(walked_ * 3.77f) * 32 * bob_;
        if (w.prone) angle = 6 + (std::min)(trail * 0.1f, 12.0f);
        angle = std::clamp(angle, w.sneaking ? 6.0f : 0.0f, w.sneaking ? 90.0f : 120.0f) * 0.01745329f;
        float side = sway / 2 * 0.01745329f;
        Body body = Pose(w);
        Vec down = Unit(body.down * std::cos(angle) + body.out * std::sin(angle) + r * std::sin(side), body.down);
        Vec across = Unit(r - down * Dot(r, down), r);
        Shape s; s.back = body.out;
        Vec top = body.top;
        for (int i = 0; i <= Segments; ++i) { s.point[i] = top + down * (SegmentLength * i); s.across[i] = across; }
        return s;
    }
};

// A hanging chain: gravity and air drag move it, and every link keeps its length, so it cannot stretch or blow up.
class Cloth {
    Vec at_[Segments + 1], before_[Segments + 1];
    Vec anchor_; float yaw_ = 0, spare_ = 0, time_ = 0; bool started_ = false, pose_ = false, sneak_ = false;

    static float Turn(float from, float to) { float d = std::fmod(to - from, 360.0f); return d > 180 ? d - 360 : d < -180 ? d + 360 : d; }

    void Hang(const Wearer& w) {
        Body body = Pose(w);
        anchor_ = body.top; yaw_ = w.yaw; spare_ = 0; pose_ = w.prone; sneak_ = w.sneaking;
        for (int i = 0; i <= Segments; ++i) at_[i] = before_[i] = body.top + body.down * (SegmentLength * i) + body.out * (0.006f * i);
        started_ = true;
    }

    void Advance(const Wearer& w, Vec top, float yaw) {
        Vec r = Right(yaw), back = Forward(yaw) * -1;
        time_ += Step;
        at_[0] = before_[0] = top;
        Vec old[Segments + 1], fix[Segments + 2];
        for (int i = 1; i <= Segments; ++i) {
            old[i] = at_[i];
            Vec velocity = (at_[i] - before_[i]) * 0.94f; // air drag: moving through still air makes it trail
            float speed = Length(velocity); if (speed > 0.6f) velocity = velocity * (0.6f / speed);
            float flutter = std::sin(time_ * 9 - i * 0.55f) * (std::min)(speed * 12, 1.0f) * 0.00035f * i / Segments;
            at_[i] = at_[i] + velocity + Vec{0, -11.0f * Step * Step, 0} + back * (0.00045f + flutter);
        }
        before_[0] = top;
        Vec predicted[Segments + 1];
        for (int i = 1; i <= Segments; ++i) predicted[i] = at_[i];
        Wearer turned = w; turned.yaw = yaw;
        Body body = Pose(turned);
        Vec rest = body.down;
        const float highest = std::clamp(rest.y + 0.3f, 0.2f, 0.99f);
        for (int pass = 0; pass < 2; ++pass) {
            Vec previous = rest;
            for (int i = 1; i <= Segments; ++i) {
                Vec link = Unit(at_[i] - at_[i - 1], previous);
                // only bends a little between neighbouring rows
                const float most = i == 1 ? 0.35f : 0.92f; // cosine of the largest bend
                if (i > 1 && Dot(link, previous) < most) {
                    Vec side = Unit(link - previous * Dot(link, previous), back);
                    link = previous * most + side * std::sqrt(1 - most * most);
                }
                // never swings up over the shoulders, however fast the fall
                if (link.y > highest) { Vec flat = Unit(Vec{link.x, 0, link.z}, back); link = flat * std::sqrt(1 - highest * highest) + Vec{0, highest, 0}; }
                at_[i] = at_[i - 1] + link * SegmentLength;
                // keep out of the body: nothing may pass in front of the back or legs
                float into = Dot(at_[i] - top, body.out);
                if (into < 0) at_[i] = at_[i] - body.out * into;
                float side = Dot(at_[i] - top, r), limit = 0.06f + 0.022f * i;
                if (std::fabs(side) > limit) at_[i] = at_[i] - r * (side - (side > 0 ? limit : -limit));
                // those two shorten the link, so give it its length back along the new direction
                at_[i] = at_[i - 1] + Unit(at_[i] - at_[i - 1], {0, -1, 0}) * SegmentLength;
                previous = Unit(at_[i] - at_[i - 1], previous);
            }
        }
        // What the links pulled a row by is taken back out of the row above's speed. Without this the
        // corrections add energy and the cape keeps swinging ("follow the leader", Müller 2012).
        for (int i = 1; i <= Segments; ++i) fix[i] = at_[i] - predicted[i];
        fix[Segments + 1] = {};
        for (int i = 1; i <= Segments; ++i) before_[i] = old[i] + fix[i + 1] * 0.9f;
    }
public:
    void Reset() { started_ = false; }
    Shape Update(const Wearer& w, float seconds) {
        Vec top = Anchor(w), jump = top - anchor_;
        if (!started_ || Dot(jump, jump) > 16 || pose_ != w.prone || !(seconds >= 0) || seconds > 0.5f) Hang(w); // teleport, respawn or a long pause
        spare_ = (std::min)(spare_ + seconds, 8 * Step); // never more than 8 steps in a frame
        if (sneak_ != w.sneaking) { sneak_ = w.sneaking; spare_ = (std::max)(spare_, Step * 1.001f); } // don't wait to leave the torso
        int steps = (int)(spare_ / Step); spare_ -= steps * Step;
        Vec from = anchor_; float fromYaw = yaw_, turn = Turn(yaw_, w.yaw);
        for (int i = 1; i <= steps; ++i) {
            float k = (float)i / steps;
            Advance(w, from + (top - from) * k, fromYaw + turn * k);
        }
        if (steps) { anchor_ = top; yaw_ = w.yaw; }
        // between steps the cape moves rigidly with the shoulders, so it stays attached at any frame rate
        Vec shift = top - anchor_;
        Shape s; Vec r = Right(w.yaw); s.back = Pose(w).out;
        for (int i = 0; i <= Segments; ++i) {
            s.point[i] = i ? at_[i] + shift : top;
            Vec down = i ? Unit(s.point[i] - s.point[i - 1], {0, -1, 0}) : Unit(at_[1] + shift - top, {0, -1, 0});
            s.across[i] = Unit(r - down * Dot(r, down), r);
        }
        return s;
    }
};
}
