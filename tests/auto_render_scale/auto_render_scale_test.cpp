// Copyright 2026, The DisplayXR Project and its contributors
// SPDX-License-Identifier: Apache-2.0
/*!
 * @file
 * @brief  dxr::AutoRenderScale against the simulated devices of
 *         auto_render_scale_cases.json. The format and the loop are in README.md;
 *         a port in another language runs the same file. What the cases cannot say
 *         (it depends on the exact steps, or on the C++ interface) is in UnitTests()
 *         and BadFileTests(). CPU only; exit 0 = pass.
 *
 *     auto_render_scale_test [cases.json] [--trace]    (--trace prints every change)
 */

#include "auto_render_scale.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

// ── A minimal JSON reader: enough for the cases file, and strict ─────────────

struct Json {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string string;
    std::vector<Json> array;
    std::map<std::string, Json> object;

    const Json* find(const char* key) const
    {
        const auto it = object.find(key);
        return it == object.end() ? nullptr : &it->second;
    }
    const Json& at(const char* key) const
    {
        const Json* v = find(key);
        if (!v) throw std::runtime_error(std::string("missing \"") + key + "\"");
        return *v;
    }
    double num() const { return need(Type::Number), number; }
    bool flag() const { return need(Type::Bool), boolean; }
    const std::string& str() const { return need(Type::String), string; }

    //! A misspelt key must not pass silently.
    void only(std::initializer_list<const char*> keys) const
    {
        need(Type::Object);
        for (const auto& kv : object) {
            const bool known = std::any_of(keys.begin(), keys.end(), [&](const char* k) { return kv.first == k; });
            if (!known) throw std::runtime_error("unknown key \"" + kv.first + "\"");
        }
    }
    void need(Type t) const
    {
        if (type != t) throw std::runtime_error("a value has the wrong type");
    }
};

class JsonReader {
public:
    explicit JsonReader(const std::string& text) : p_(text.c_str()), begin_(p_) {}
    Json document()
    {
        Json v = value();
        space();
        if (*p_) fail("text after the end");
        return v;
    }

private:
    [[noreturn]] void fail(const char* what) const
    {
        throw std::runtime_error(std::string(what) + " at byte " + std::to_string(p_ - begin_));
    }
    void space()
    {
        while (*p_ == ' ' || *p_ == '\n' || *p_ == '\r' || *p_ == '\t') ++p_;
    }
    bool take(char c)
    {
        space();
        if (*p_ != c) return false;
        ++p_;
        return true;
    }
    void expect(char c)
    {
        if (!take(c)) fail("unexpected character");
    }
    bool word(const char* w)
    {
        const std::size_t n = std::strlen(w);
        if (std::strncmp(p_, w, n) != 0) return false;
        p_ += n;
        return true;
    }
    std::string text()
    {
        expect('"');
        std::string s;
        for (; *p_ != '"'; ++p_) {
            if (!*p_ || *p_ == '\\') fail("unsupported string");  // no escapes in the cases file
            s += *p_;
        }
        ++p_;
        return s;
    }
    Json value()
    {
        space();
        Json v;
        if (*p_ == '{') {
            ++p_;
            v.type = Json::Type::Object;
            if (take('}')) return v;
            do {
                const std::string key = text();
                expect(':');
                if (!v.object.emplace(key, value()).second) fail("a key twice");
            } while (take(','));
            expect('}');
        } else if (*p_ == '[') {
            ++p_;
            v.type = Json::Type::Array;
            if (take(']')) return v;
            do v.array.push_back(value());
            while (take(','));
            expect(']');
        } else if (*p_ == '"') {
            v.type = Json::Type::String;
            v.string = text();
        } else if (word("true")) {
            v.type = Json::Type::Bool;
            v.boolean = true;
        } else if (word("false")) {
            v.type = Json::Type::Bool;
        } else if (word("null")) {
            // v is null
        } else {
            char* end = nullptr;
            v.type = Json::Type::Number;
            v.number = std::strtod(p_, &end);
            if (end == p_) fail("unexpected character");
            p_ = end;
        }
        return v;
    }

    const char* p_;
    const char* begin_;
};

// ── The simulated device (README.md, "The loop") ─────────────────────────────

struct Device {
    double periodMs = 1000.0 / 60.0;
    double fixed = 0.0;
    double pixels = 1.0;
    double extraSaves = 0.0;
    double pacing = 1.0;
    double jitter = 0.0;
    std::string vsync = "buffered";
    double boostAbove = 0.0, boostForS = 0.0, boostCost = 0.0;
    double rampExtra = 0.0, rampForS = 0.0;

    void set(const Json& j)
    {
        j.only({"periodMs", "fixed", "pixels", "extraSaves", "pacing", "jitter", "vsync", "boost", "ramp"});
        const auto num = [&](const char* key, double& out) {
            if (const Json* v = j.find(key)) out = v->num();
        };
        num("periodMs", periodMs);
        num("fixed", fixed);
        num("pixels", pixels);
        num("extraSaves", extraSaves);
        num("pacing", pacing);
        num("jitter", jitter);
        if (const Json* v = j.find("vsync")) {
            vsync = v->str();
            if (vsync != "buffered" && vsync != "whole" && vsync != "off") throw std::runtime_error("vsync?");
        }
        if (const Json* v = j.find("boost")) {
            v->only({"above", "forS", "cost"});
            boostAbove = v->at("above").num();
            boostForS = v->at("forS").num();
            boostCost = v->at("cost").num();
        }
        if (const Json* v = j.find("ramp")) {
            v->only({"extra", "forS"});
            rampExtra = v->at("extra").num();
            rampForS = v->at("forS").num();
        }
    }
};

dxr::AutoRenderScaleConfig ReadConfig(const Json& j)
{
    j.only({"floor", "startScale", "extraStep", "extraStepFirst", "targetRatio", "gainThreshold", "stepsWithoutGain",
            "worseBy", "onTimeS", "onTimeAgainS", "retestAfterS", "retestMaxS", "judgeLowering", "lowerAgainS", "climbBudget",
            "rememberAfterS", "afterLoadS", "afterLoadWaitS", "minWaitS", "maxWaitS", "minPeriodMs", "stateExpiryS"});
    dxr::AutoRenderScaleConfig c;
    const auto num = [&](const char* key, double& out) {
        if (const Json* v = j.find(key)) out = v->num();
    };
    num("floor", c.floor);
    num("startScale", c.startScale);
    num("targetRatio", c.targetRatio);
    num("gainThreshold", c.gainThreshold);
    num("worseBy", c.worseBy);
    num("onTimeS", c.onTimeS);
    num("onTimeAgainS", c.onTimeAgainS);
    num("retestAfterS", c.retestAfterS);
    num("retestMaxS", c.retestMaxS);
    num("lowerAgainS", c.lowerAgainS);
    num("climbBudget", c.climbBudget);
    num("rememberAfterS", c.rememberAfterS);
    num("afterLoadS", c.afterLoadS);
    num("afterLoadWaitS", c.afterLoadWaitS);
    num("minWaitS", c.minWaitS);
    num("maxWaitS", c.maxWaitS);
    num("minPeriodMs", c.minPeriodMs);
    num("stateExpiryS", c.stateExpiryS);
    if (const Json* v = j.find("stepsWithoutGain")) c.stepsWithoutGain = static_cast<int>(v->num());
    if (const Json* v = j.find("judgeLowering")) c.judgeLowering = v->flag();
    if (const Json* v = j.find("extraStep")) c.extraStep = v->flag();
    if (const Json* v = j.find("extraStepFirst")) c.extraStepFirst = v->flag();
    return c;
}

//! What a window check looks at: one entry per frame.
struct Sample {
    double t;
    double scale;
    bool extraStep;
    bool changed;
    dxr::AutoRenderScale::Reason reason;
    double rememberedScale;
    double periods;  // the interval, in display periods
};

struct Event {
    double t;
    const Json* json;
};

struct Case {
    const Json& json;
    bool trace;
    dxr::AutoRenderScale ctl;
    Device dev;
    double clock = 0.0;
    double debt = 0.0;     // render time not yet absorbed, in periods
    double boostedS = 0.0;
    double loadedAtS = -1.0;  // < 0: no load yet
    // What an app knows that only listens to frame()
    float appScale = 1.0f;
    bool appExtra = false;
    bool first = true;        // no frame() yet
    bool tell = true;         // the next frame() has to return true
    std::vector<Sample> samples;
    std::vector<std::string> failures;
    int checks = 0;

    Case(const Json& j, bool withTrace)
        : json(j), trace(withTrace), ctl(j.find("config") ? ReadConfig(j.at("config")) : dxr::AutoRenderScaleConfig())
    {
        j.only({"name", "config", "device", "events", "checks"});
        dev.set(j.at("device"));
    }

    static double rounded(float scale) { return std::round(static_cast<double>(scale) * 1000.0) / 1000.0; }
    double scale() const { return rounded(ctl.scale()); }

    void check(bool ok, const std::string& what)
    {
        ++checks;
        if (!ok) failures.push_back(what);
    }

    void step(double intervalMs, double periodMs)
    {
        clock += intervalMs / 1000.0;
        const double before = scale();
        const bool extraBefore = ctl.extraStep();
        const bool told = ctl.frame({clock, periodMs});
        const auto& last = ctl.lastChange();
        const bool changed = before != scale() || extraBefore != ctl.extraStep();
        if (told != (changed || tell)) check(false, "frame() did not report a change correctly");
        if (told) {
            if (last.scale != ctl.scale() || last.extraStep != ctl.extraStep() || (!first && last.previous != appScale))
                check(false, "lastChange() does not match the change");
            appScale = last.scale;
            appExtra = last.extraStep;
        }
        if (appScale != ctl.scale() || appExtra != ctl.extraStep()) check(false, "the app was not told about the state");
        first = tell = false;
        if (changed && trace)
            std::printf("    %10.4f  %.3f -> %.3f%s  %s  (%.2f ms)\n", clock, before, scale(),
                        ctl.extraStep() ? " + extra" : "", dxr::AutoRenderScale::reasonName(last.reason),
                        ctl.intervalMs());
        samples.push_back({clock, scale(), ctl.extraStep(), changed, last.reason, rounded(ctl.stateToSave().scale), intervalMs / periodMs});
    }

    void deviceFrame()
    {
        const double s = scale();
        double px = dev.pixels * s * s;
        if (ctl.extraStep()) px *= 1.0 - dev.extraSaves;
        if (loadedAtS >= 0.0 && dev.rampForS > 0.0)
            px *= 1.0 + dev.rampExtra * std::max(0.0, 1.0 - (clock - loadedAtS) / dev.rampForS);
        double cost = dev.fixed + px;
        const bool high = dev.boostForS > 0.0 && s > dev.boostAbove;
        if (high && boostedS < dev.boostForS) cost = dev.boostCost;
        double periods = std::max(1.0, cost - 1e-6);
        if (dev.vsync == "buffered") {
            debt += periods;
            periods = std::floor(debt + 1e-9);
            debt -= periods;
        } else if (dev.vsync == "whole") {
            periods = std::ceil(periods);
        }
        periods *= dev.pacing + dev.jitter * std::sin(clock * 1.7);
        const double intervalMs = periods * dev.periodMs;
        step(intervalMs, dev.periodMs);
        boostedS = high ? boostedS + intervalMs / 1000.0 : 0.0;
    }

    //! Also for the events that never come to run.
    static void checkEvent(const Json& e)
    {
        e.only({"t", "everyS", "times", "device", "pause", "reset", "load", "restore", "allowExtraStep", "frames"});
        if (e.object.size() <= 1u + (e.find("times") ? 2u : 0u)) throw std::runtime_error("an event without anything to do");
        if (const Json* v = e.find("device")) Device().set(*v);
        if (const Json* v = e.find("pause")) v->only({"forS"});
        if (const Json* v = e.find("restore")) v->only({"scale", "extraStep", "ageS"});
        if (const Json* v = e.find("frames")) v->only({"count", "intervalMs", "periodMs", "pauseS"});
        for (const char* key : {"reset", "load", "allowExtraStep"})
            if (const Json* v = e.find(key)) v->flag();
    }

    void apply(const Json& e)
    {
        if (const Json* v = e.find("device")) dev.set(*v);
        if (const Json* v = e.find("pause")) ctl.pause(clock, v->at("forS").num());
        const auto on = [&](const char* key) { return e.find(key) && e.at(key).flag(); };
        if (on("reset")) ctl.reset();
        if (on("load")) {
            loadedAtS = clock;
            ctl.loaded(clock);
        }
        if (const Json* v = e.find("allowExtraStep")) {
            tell |= ctl.extraStep() && !v->flag();
            ctl.allowExtraStep(v->flag());
        }
        if (const Json* v = e.find("restore")) {
            ctl.restore(static_cast<float>(v->at("scale").num()), v->at("extraStep").flag(), v->at("ageS").num());
            tell = true;
        }
        if (const Json* v = e.find("frames")) {
            const Json* period = v->find("periodMs");
            const Json* pause = v->find("pauseS");
            for (int i = 0; i < static_cast<int>(v->at("count").num()); i++) {
                if (pause) ctl.pause(clock, pause->num());
                step(v->at("intervalMs").num(), period ? period->num() : dev.periodMs);
            }
        }
    }

    static std::string range(const Json& r) { return "[" + fmt(r.array.at(0).num()) + ", " + fmt(r.array.at(1).num()) + "]"; }
    static std::string fmt(double v)
    {
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%.4g", v);
        return buf;
    }
    static bool within(double v, const Json& r, double tolerance)
    {
        r.need(Json::Type::Array);
        if (r.array.size() != 2) throw std::runtime_error("a range has two numbers");
        return v >= r.array.at(0).num() - tolerance && v <= r.array.at(1).num() + tolerance;
    }

    void checkPoint(const Json& c)
    {
        c.only({"t", "scale", "extraStep", "reason", "intervalMs", "remembered"});
        if (c.object.size() < 2) throw std::runtime_error("a check that checks nothing");
        const std::string at = "at " + fmt(c.at("t").num()) + " s: ";
        if (const Json* v = c.find("scale")) check(within(scale(), *v, 1e-4), at + "scale " + fmt(scale()) + " not in " + range(*v));
        if (const Json* v = c.find("extraStep")) check(ctl.extraStep() == v->flag(), at + "extraStep");
        if (const Json* v = c.find("intervalMs"))
            check(within(ctl.intervalMs(), *v, 0.0), at + "interval " + fmt(ctl.intervalMs()) + " not in " + range(*v));
        if (const Json* v = c.find("remembered")) {
            v->only({"scale", "extraStep", "held"});
            const auto saved = ctl.stateToSave();
            const double s = rounded(saved.scale);
            check(within(s, v->at("scale"), 1e-4), at + "remembered " + fmt(s) + " not in " + range(v->at("scale")));
            if (const Json* x = v->find("extraStep")) check(saved.extraStep == x->flag(), at + "remembered extraStep");
            if (const Json* x = v->find("held")) check(saved.held == x->flag(), at + "remembered held");
        }
        if (const Json* v = c.find("reason")) {
            const std::string is = dxr::AutoRenderScale::reasonName(ctl.lastChange().reason);
            check(is == v->str(), at + "reason " + is + ", not " + v->str());
        }
    }

    void checkWindow(const Json& c)
    {
        c.only({"from", "to", "scale", "extraStep", "changes", "reasons", "remembered", "missing"});
        if (c.object.size() < 3) throw std::runtime_error("a check that checks nothing");
        const double from = c.at("from").num();
        const double to = c.at("to").num();
        const std::string in = fmt(from) + " to " + fmt(to) + " s: ";
        int changes = 0;
        std::map<std::string, int> reasons;
        double lo = 1e9, hi = -1e9, savedLo = 1e9, savedHi = -1e9;
        bool extraAlways = true, extraNever = true;
        double allPeriods = 0.0, missedPeriods = 0.0, blockPeriods = 0.0;
        int blockFrames = 0;
        for (const Sample& s : samples) {
            if (s.t < from || s.t > to) continue;
            blockPeriods += s.periods;
            if (++blockFrames >= 6 && blockPeriods >= 30.0) {
                allPeriods += blockPeriods;
                if (blockPeriods > 1.12 * blockFrames) missedPeriods += blockPeriods;
                blockPeriods = blockFrames = 0;
            }
            lo = std::min(lo, s.scale);
            hi = std::max(hi, s.scale);
            savedLo = std::min(savedLo, s.rememberedScale);
            savedHi = std::max(savedHi, s.rememberedScale);
            (s.extraStep ? extraNever : extraAlways) = false;
            if (s.changed) {
                ++changes;
                ++reasons[dxr::AutoRenderScale::reasonName(s.reason)];
            }
        }
        check(hi >= lo, in + "no frames");
        if (const Json* v = c.find("changes")) check(within(changes, *v, 0.0), in + fmt(changes) + " changes, not " + range(*v));
        if (const Json* v = c.find("scale"))
            check(within(lo, *v, 1e-4) && within(hi, *v, 1e-4), in + "scale " + fmt(lo) + " to " + fmt(hi) + " not in " + range(*v));
        if (const Json* v = c.find("remembered")) {
            v->only({"scale"});
            const Json& r = v->at("scale");
            check(within(savedLo, r, 1e-4) && within(savedHi, r, 1e-4),
                  in + "remembered " + fmt(savedLo) + " to " + fmt(savedHi) + " not in " + range(r));
        }
        if (const Json* v = c.find("missing")) {
            const double share = allPeriods > 0.0 ? missedPeriods / allPeriods : 0.0;
            check(within(share, *v, 0.0), in + "missing frames " + fmt(share) + " of the time, not " + range(*v));
        }
        if (const Json* v = c.find("extraStep")) check(v->flag() ? extraAlways : extraNever, in + "extraStep");
        if (const Json* v = c.find("reasons")) {
            v->need(Json::Type::Object);
            for (const auto& r : v->object) {
                bool known = false;
                for (int i = 0; i <= static_cast<int>(dxr::AutoRenderScale::Reason::ExtraStepOff); i++)
                    known |= r.first == dxr::AutoRenderScale::reasonName(static_cast<dxr::AutoRenderScale::Reason>(i));
                check(known, "unknown reason " + r.first);
                check(within(reasons[r.first], r.second, 0.0), in + fmt(reasons[r.first]) + " x " + r.first + ", not " + range(r.second));
            }
        }
    }

    void run()
    {
        std::vector<Event> events;
        if (const Json* list = json.find("events")) {
            list->need(Json::Type::Array);
            for (const Json& e : list->array) {
                checkEvent(e);
                const int times = e.find("times") ? static_cast<int>(e.at("times").num()) : 1;
                for (int k = 0; k < times; k++)
                    events.push_back({e.at("t").num() + (k ? k * e.at("everyS").num() : 0.0), &e});
            }
        }
        std::stable_sort(events.begin(), events.end(), [](const Event& a, const Event& b) { return a.t < b.t; });

        std::vector<Event> points;
        double endS = 0.0;
        json.at("checks").need(Json::Type::Array);
        for (const Json& c : json.at("checks").array) {
            if (c.find("t")) points.push_back({c.at("t").num(), &c});
            endS = std::max(endS, c.at(c.find("t") ? "t" : "to").num());
        }
        if (json.at("checks").array.empty()) throw std::runtime_error("no checks");
        std::stable_sort(points.begin(), points.end(), [](const Event& a, const Event& b) { return a.t < b.t; });

        if (!events.empty() && events.back().t > endS) throw std::runtime_error("an event after the end");

        std::size_t e = 0, p = 0;
        for (;;) {
            // What is due, in order of time; at the same time a check comes before an event.
            for (;;) {
                const bool pointDue = p < points.size() && points[p].t <= clock;
                const bool eventDue = e < events.size() && events[e].t <= clock;
                if (pointDue && (!eventDue || points[p].t <= events[e].t)) checkPoint(*points[p++].json);
                else if (eventDue) apply(*events[e++].json);
                else break;
            }
            if (clock >= endS) break;
            deviceFrame();
        }
        for (const Json& c : json.at("checks").array)
            if (!c.find("t")) checkWindow(c);
    }
};

// ── What the cases cannot say ────────────────────────────────────────────────

using Ctl = dxr::AutoRenderScale;

int Expect(bool ok, const char* what)
{
    std::printf("%s  unit: %s\n", ok ? "ok  " : "FAIL", what);
    return ok ? 0 : 1;
}

struct Player {
    Ctl ctl;
    double nowS = 0.0;
    int failedRaises = 0;
    explicit Player(const dxr::AutoRenderScaleConfig& c = {}) : ctl(c) {}
    //! True if the last of them reported a change.
    bool frames(int count, double ms)
    {
        bool told = false;
        for (int i = 0; i < count; i++) {
            nowS += ms / 1000.0;
            told = ctl.frame({nowS, 1000.0 / 60.0});
            failedRaises += told && ctl.lastChange().reason == Ctl::Reason::RaiseFailed;
        }
        return told;
    }
    bool until(Ctl::Reason reason, double ms)
    {
        for (int i = 0; i < 100000; i++)
            if (frames(1, ms) && ctl.lastChange().reason == reason) return true;
        return false;
    }
};

int UnitTests()
{
    int failed = 0;
    const double ok = 1000.0 / 60.0;
    dxr::AutoRenderScaleConfig judged;
    judged.judgeLowering = true;
    judged.lowerAgainS = 1e9;
    {
        dxr::AutoRenderScaleConfig c;
        c.startScale = 0.6;
        Player p(c);
        const bool told = p.frames(1, ok);
        failed += Expect(told && p.ctl.lastChange().reason == Ctl::Reason::Start && p.ctl.lastChange().scale == 0.6f,
                         "the first frame() reports the starting scale");
        failed += Expect(!p.frames(1, ok), "and only the first");
    }
    {
        Player p;
        p.frames(100, ok);
        p.ctl.restore(0.5f, false, 0.0);
        p.ctl.reset();  // the app has not heard of the restored state yet
        const bool told = p.frames(1, ok);
        const auto& c = p.ctl.lastChange();
        failed += Expect(told && c.reason == Ctl::Reason::Restored && c.scale == 0.5f && c.previous == 1.0f,
                         "the first frame() after restore() reports it");
    }
    {
        Player p;
        p.ctl.pause(0.0, 5.0);
        failed += Expect(p.frames(1, ok), "also during a pause");
    }
    {
        // The device gets slower just when a re-test begins, and is so for a while after it, twice.
        Player p(judged);
        p.frames(16, 70.0);
        bool tested = true;
        for (int i = 0; i < 2; i++) {
            tested &= p.until(Ctl::Reason::Retest, 33.5) && p.until(Ctl::Reason::RaiseFailed, 70.0);
            p.frames(60, 70.0);
        }
        p.frames(1000, 33.5);
        failed += Expect(tested && p.ctl.scale() < 1.0f && !p.ctl.stateToSave().held, "slow spells during the re-tests do not confirm");
        p.frames(3000, 33.5);
        failed += Expect(tested && p.ctl.scale() == 1.0f, "and the next re-test sends the scale back up");
    }
    {
        // A reset in the middle of the climb: 1 is still where it has to go.
        Player p(judged);
        p.frames(16, 70.0);
        const bool climbing = p.until(Ctl::Reason::NotPixelBound, 33.5) && p.ctl.scale() < 1.0f;
        p.ctl.reset();
        p.frames(3000, 33.5);
        failed += Expect(climbing && p.ctl.scale() == 1.0f, "a reset during the climb does not strand the scale");
    }
    {
        // Slow until the re-test, then a device that fits at 0.7.
        Player p(judged);
        const bool tested = p.until(Ctl::Reason::Missed, 60.0) && p.until(Ctl::Reason::Retest, 45.0);
        for (int i = 0; i < 4000; i++) {
            const double s = static_cast<double>(p.ctl.scale());
            p.frames(1, ok * std::max(1.0, 2.04 * s * s));
        }
        failed += Expect(tested && p.ctl.scale() > 0.6f && p.ctl.scale() < 0.8f && !p.ctl.notPixelBound(),
                         "the climb stops where frames that were on time are missed again");
    }
    {
        // The zero point of the clock does not matter.
        Player p;
        p.nowS = -1000.0;
        const bool lowered = p.until(Ctl::Reason::Missed, 40.0) && p.nowS < -990.0;
        p.ctl.pause(p.nowS, 5.0);
        const double pausedS = p.nowS;
        p.frames(3000, ok);
        failed += Expect(lowered && p.nowS < 0.0 && p.ctl.scale() == 1.0f && p.nowS - pausedS > 5.0, "a clock below zero");
        p.ctl.loaded(p.nowS);
        const double loadedS = p.nowS;
        p.until(Ctl::Reason::Missed, 40.0);
        const double lowS = p.nowS;
        p.until(Ctl::Reason::RaiseTrial, ok);
        failed += Expect(p.nowS < loadedS + 30.0 && p.nowS - lowS < 3.5, "and loaded() below zero");
    }
    {
        // Frames that were already on their way when the scale changed.
        Player p;
        p.until(Ctl::Reason::Missed, 40.0);
        const bool raised = p.until(Ctl::Reason::RaiseTrial, ok);
        p.frames(4, 60.0);
        p.frames(150, ok);
        failed += Expect(raised && p.failedRaises == 0, "the first 4 frames after a change are not measured");
        p.until(Ctl::Reason::RaiseTrial, ok);
        p.frames(8, 60.0);
        p.frames(150, ok);
        failed += Expect(p.failedRaises == 1, "but the ones after them are");
    }
    return failed;
}

//! A mistake in a cases file must not pass.
int BadFileTests()
{
    const auto runs = [](const std::string& rest) {
        try {
            const Json j = JsonReader("{\"name\":\"a\",\"device\":{}," + rest + "}").document();
            Case c(j, false);
            c.run();
            return c.failures.empty();
        } catch (const std::exception&) {
            return false;
        }
    };
    const std::string checks = "\"checks\":[{\"t\":1,\"scale\":[1,1]}]";
    int failed = Expect(runs(checks), "a good case passes");
    const std::pair<const char*, std::string> bad[] = {
        {"events as an object", "\"events\":{\"t\":0,\"reset\":true}," + checks},
        {"an event after the end", "\"events\":[{\"t\":9,\"reset\":true}]," + checks},
        {"an unknown key in an event", "\"events\":[{\"t\":0,\"rest\":true}]," + checks},
        {"an unknown key inside an event", "\"events\":[{\"t\":0,\"pause\":{\"forS\":1,\"x\":1}}]," + checks},
        {"an event without anything to do", "\"events\":[{\"t\":0}]," + checks},
        {"a check with only t", "\"checks\":[{\"t\":1}]"},
        {"a check with only from and to", "\"checks\":[{\"from\":0,\"to\":1}]"},
        {"reasons as an array", "\"checks\":[{\"from\":0,\"to\":1,\"reasons\":[1]}]"},
        {"checks as an object", "\"checks\":{\"t\":1,\"scale\":[1,1]}"},
        {"a range with one number", "\"checks\":[{\"t\":1,\"scale\":[1]}]"},
        {"\"reset\": false resets", "\"events\":[{\"t\":0.5,\"reset\":false}],\"checks\":[{\"t\":1,\"reason\":\"Reset\"}]"},
    };
    for (const auto& b : bad) failed += Expect(!runs(b.second), (std::string("refused: ") + b.first).c_str());
    return failed;
}

}  // namespace

int main(int argc, char** argv)
{
    std::string path = DXR_AUTO_RENDER_SCALE_CASES;
    bool trace = false;
    for (int i = 1; i < argc; i++) {
        if (std::strcmp(argv[i], "--trace") == 0) trace = true;
        else path = argv[i];
    }
    int cases = 0, failedCases = 0, checks = 0, failedChecks = 0;
    try {
        std::ifstream file(path, std::ios::binary);
        if (!file) throw std::runtime_error("cannot read " + path);
        std::stringstream text;
        text << file.rdbuf();
        const Json doc = JsonReader(text.str()).document();
        if (doc.at("schema").num() != 1.0) throw std::runtime_error("unknown schema");
        for (const Json& j : doc.at("cases").array) {
            const std::string& name = j.at("name").str();
            std::vector<std::string> failures;
            try {
                j.at("config").at("judgeLowering").flag();  // every case says which mode it is for
                Case c(j, trace);
                c.run();
                checks += c.checks;
                failures = c.failures;
            } catch (const std::exception& ex) {
                failures.push_back(ex.what());
            }
            ++cases;
            failedCases += !failures.empty();
            failedChecks += static_cast<int>(failures.size());
            std::printf("%s  %s\n", failures.empty() ? "ok  " : "FAIL", name.c_str());
            for (const std::string& f : failures) std::printf("        %s\n", f.c_str());
        }
        if (cases == 0) throw std::runtime_error("no cases");
        const int bad = UnitTests() + BadFileTests();
        failedCases += bad;
        failedChecks += bad;
    } catch (const std::exception& ex) {
        std::fprintf(stderr, "%s\n", ex.what());
        return 1;
    }
    std::printf("%d/%d cases passed, %d checks, %d failed\n", cases - failedCases, cases, checks, failedChecks);
    return failedCases == 0 ? 0 : 1;
}
