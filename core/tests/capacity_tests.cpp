// PenguinDS - pruebas portables del sistema de capacidad (fases 1-7).
// Compila con cualquier C++17; se ejecuta en PC o via adb en un telefono Android.
#include "penguinds/Capacity.h"
#include "penguinds/HardwareProfile.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

using namespace penguinds;

namespace {

int g_failures = 0;
int g_checks = 0;

void Check(bool cond, const char* expr, int line)
{
    ++g_checks;
    if (!cond) {
        ++g_failures;
        std::printf("FAIL line %d: %s\n", line, expr);
    }
}

#define CHECK(cond) Check(static_cast<bool>(cond), #cond, __LINE__)

CapacitySample GoodSample()
{
    CapacitySample s{};
    s.minFps = 60.0f;
    s.frameP95Ms = 16.0f;
    s.frameP99Ms = 17.0f;
    s.thermalStatus = 0;
    s.availableMemMiB = 2048;
    s.encoderOpenFailures = 0;
    s.maxEncoderQueue = 0;
    s.networkLatencyMs = 8.0f;
    s.lossPercent = 0.0f;
    return s;
}

CapacityFingerprint BaseFingerprint()
{
    CapacityFingerprint fp{};
    fp.deviceModel = "TECNO LG6n";
    fp.socModel = "MediaTek MT6769V/CZ";
    fp.abi = "arm64-v8a";
    fp.coreVersion = "0.1.6";
    fp.coreCommit = "3022430";
    fp.kernelRelease = "4.19.191-perf+";
    fp.kernelVersion = "Linux version 4.19.191 (build@host) #1 SMP PREEMPT";
    fp.romHash = 0xFEDCBA9876543210ULL;
    fp.threadedRender = 1;
    fp.depth16Bit = 0;
    fp.videoFilter = 0;
    fp.frameSkipMode = 0;
    fp.maxConsecutiveFrameSkips = 0;
    fp.delegateAudioSpu = 0;
    fp.netProfile = 1;
    fp.bitrateKbps = 1600;
    fp.keyframeMs = 1500;
    fp.adaptivePerformance = 0;
    fp.lowBandwidthRgb565 = 0;
    fp.useJit = 1;
    return fp;
}

void TestSampleEvaluation()
{
    const CapacityThresholds t{};
    CHECK(EvaluateCapacitySample(GoodSample(), t).pass);

    CapacitySample s = GoodSample();
    s.minFps = 54.9f;
    auto e = EvaluateCapacitySample(s, t);
    CHECK(!e.pass && e.failedMetric == "fps");

    s = GoodSample();
    s.frameP95Ms = 18.01f;
    e = EvaluateCapacitySample(s, t);
    CHECK(!e.pass && e.failedMetric == "frame_p95");

    s = GoodSample();
    s.thermalStatus = 3;
    e = EvaluateCapacitySample(s, t);
    CHECK(!e.pass && e.failedMetric == "thermal");

    s = GoodSample();
    s.availableMemMiB = 299;
    e = EvaluateCapacitySample(s, t);
    CHECK(!e.pass && e.failedMetric == "memory");

    s = GoodSample();
    s.encoderOpenFailures = 1;
    e = EvaluateCapacitySample(s, t);
    CHECK(!e.pass && e.failedMetric == "encoder");

    s = GoodSample();
    s.minFps = NAN;
    e = EvaluateCapacitySample(s, t);
    CHECK(!e.pass && e.failedMetric == "invalid");
}

void TestFingerprint()
{
    const auto a = BaseFingerprint();
    auto b = BaseFingerprint();
    CHECK(a == b);
    CHECK(a.Hash() == b.Hash());
    CHECK(!a.CanonicalString().empty());

    // Cualquier elemento de la huella invalida la calibracion.
    b = BaseFingerprint(); b.deviceModel = "otro"; CHECK(a != b); CHECK(CalibrationInvalidationReason({true, a, 3}, b) == "modelo_dispositivo");
    b = BaseFingerprint(); b.socModel = "otro"; CHECK(a != b); CHECK(CalibrationInvalidationReason({true, a, 3}, b) == "soc");
    b = BaseFingerprint(); b.abi = "armeabi-v7a"; CHECK(a != b); CHECK(CalibrationInvalidationReason({true, a, 3}, b) == "abi");
    b = BaseFingerprint(); b.coreVersion = "0.1.7"; CHECK(a != b); CHECK(CalibrationInvalidationReason({true, a, 3}, b) == "version_nucleo");
    b = BaseFingerprint(); b.coreCommit = "abcdef0"; CHECK(a != b); CHECK(CalibrationInvalidationReason({true, a, 3}, b) == "version_nucleo");
    b = BaseFingerprint(); b.kernelRelease = "4.19.192"; CHECK(a != b); CHECK(CalibrationInvalidationReason({true, a, 3}, b) == "kernel");
    b = BaseFingerprint(); b.kernelVersion = "otro kernel"; CHECK(a != b); CHECK(CalibrationInvalidationReason({true, a, 3}, b) == "kernel");
    b = BaseFingerprint(); b.romHash ^= 1; CHECK(a != b); CHECK(CalibrationInvalidationReason({true, a, 3}, b) == "rom");
    b = BaseFingerprint(); b.threadedRender = 0; CHECK(CalibrationInvalidationReason({true, a, 3}, b) == "threaded_render");
    b = BaseFingerprint(); b.depth16Bit = 1; CHECK(CalibrationInvalidationReason({true, a, 3}, b) == "depth_16");
    b = BaseFingerprint(); b.videoFilter = 1; CHECK(CalibrationInvalidationReason({true, a, 3}, b) == "filtro_video");
    b = BaseFingerprint(); b.frameSkipMode = 2; CHECK(CalibrationInvalidationReason({true, a, 3}, b) == "frame_skip");
    b = BaseFingerprint(); b.maxConsecutiveFrameSkips = 3; CHECK(CalibrationInvalidationReason({true, a, 3}, b) == "frame_skip");
    b = BaseFingerprint(); b.delegateAudioSpu = 1; CHECK(CalibrationInvalidationReason({true, a, 3}, b) == "audio_delegado");
    b = BaseFingerprint(); b.netProfile = 2; CHECK(CalibrationInvalidationReason({true, a, 3}, b) == "perfil_red");
    b = BaseFingerprint(); b.bitrateKbps = 800; CHECK(CalibrationInvalidationReason({true, a, 3}, b) == "perfil_red");
    b = BaseFingerprint(); b.keyframeMs = 1000; CHECK(CalibrationInvalidationReason({true, a, 3}, b) == "perfil_red");
    b = BaseFingerprint(); b.adaptivePerformance = 1; CHECK(CalibrationInvalidationReason({true, a, 3}, b) == "adaptive_performance");
    b = BaseFingerprint(); b.lowBandwidthRgb565 = 1; CHECK(CalibrationInvalidationReason({true, a, 3}, b) == "rgb565");
    b = BaseFingerprint(); b.useJit = 0; CHECK(CalibrationInvalidationReason({true, a, 3}, b) == "jit");

    Config cfg{};
    cfg.threadedRender = true;
    cfg.depth16Bit = true;
    cfg.frameSkipMode = FrameSkipMode::kAutomatic;
    cfg.maxConsecutiveFrameSkips = 2;
    cfg.adaptivePerformance = true;
    cfg.useJit = true;
    const auto made = MakeCapacityFingerprint("m", "s", "arm64-v8a", "0.1.6", "3022430", "rel", "ver", 0x8000000000000001ULL,
                                               cfg, 1, 2, 800, 1000, true, true);
    CHECK(made.deviceModel == "m" && made.socModel == "s" && made.abi == "arm64-v8a");
    CHECK(made.coreVersion == "0.1.6" && made.coreCommit == "3022430");
    CHECK(made.kernelRelease == "rel" && made.kernelVersion == "ver");
    CHECK(made.romHash == 0x8000000000000001ULL);
    CHECK(made.threadedRender == 1 && made.depth16Bit == 1 && made.videoFilter == 1);
    CHECK(made.frameSkipMode == static_cast<int>(FrameSkipMode::kAutomatic) && made.maxConsecutiveFrameSkips == 2);
    CHECK(made.adaptivePerformance == 1 && made.useJit == 1);
    CHECK(made.delegateAudioSpu == 1 && made.netProfile == 2 && made.bitrateKbps == 800 && made.keyframeMs == 1000);
    CHECK(made.lowBandwidthRgb565 == 1);
}

void TestCalibrationRecordJson()
{
    CalibrationRecord r{};
    r.valid = true;
    r.fingerprint = BaseFingerprint();
    r.measuredGuests = 4;
    r.cpuCapacity = 5;
    r.ramCapacity = 4;
    r.encoderCapacity = 3;
    r.radioCapacity = 6;
    r.thermalCapacity = 4;
    r.limitingFactor = static_cast<int>(LimitingFactor::Ram);
    r.confirmSeconds = 300;
    r.timestampMs = 1798000000123LL;
    r.observedMinFps = 59.5f;
    r.observedP95Ms = 16.5f;
    r.observedMaxTempC = 41.25f;
    r.observedThermalStatus = 1;
    r.availableEncoders = 3;
    r.encoderFallbackUsed = false;
    r.notes = "prueba \"comillas\" y \\ barra";

    const std::string json = CalibrationToJson(r);
    CHECK(json.find("\"romHash\":18364758544493064720") != std::string::npos);
    CalibrationRecord parsed{};
    CHECK(CalibrationFromJson(json, parsed));
    CHECK(parsed.valid == r.valid);
    CHECK(parsed.fingerprint == r.fingerprint);
    CHECK(parsed.fingerprint.romHash == r.fingerprint.romHash);
    CHECK(parsed.measuredGuests == 4 && parsed.cpuCapacity == 5 && parsed.ramCapacity == 4);
    CHECK(parsed.encoderCapacity == 3 && parsed.radioCapacity == 6 && parsed.thermalCapacity == 4);
    CHECK(parsed.limitingFactor == static_cast<int>(LimitingFactor::Ram));
    CHECK(parsed.confirmSeconds == 300 && parsed.timestampMs == r.timestampMs);
    CHECK(std::fabs(parsed.observedMinFps - 59.5f) < 0.01f);
    CHECK(parsed.observedThermalStatus == 1 && parsed.availableEncoders == 3);
    CHECK(parsed.notes == r.notes);
    CHECK(IsCalibrationValid(parsed, BaseFingerprint()));

    auto changed = BaseFingerprint();
    changed.kernelVersion = "kernel nuevo";
    CHECK(!IsCalibrationValid(parsed, changed));
    CHECK(CalibrationInvalidationReason(parsed, changed) == "kernel");
    CHECK(CalibrationInvalidationReason(CalibrationRecord{}, BaseFingerprint()) == "sin_calibracion");

    // JSON invalido / sin huella no debe considerarse valido.
    CalibrationRecord bad{};
    CHECK(!CalibrationFromJson("", bad));
    CHECK(!CalibrationFromJson("{}", bad));
    CHECK(!CalibrationFromJson("not json", bad));
    CalibrationRecord noFp{};
    CHECK(CalibrationFromJson("{\"valid\":true,\"measuredGuests\":3}", noFp));
    CHECK(!noFp.valid);
}

void TestCalibrationPlannerLadderAndConfirm()
{
    CalibrationPlanner::Config c{};
    c.minGuests = 1;
    c.maxGuests = 7;
    c.warmupSec = 10;
    c.stepSec = 60;
    c.confirmSec = 300;
    CalibrationPlanner p;
    p.Start(0, c);
    auto st = p.GetStatus(0);
    CHECK(st.phase == CalibrationPlanner::Phase::Warmup && st.currentLevel == 1);
    CHECK(!p.IsFinished());

    // Emite muestras 1 Hz. N=1 vale, N=2 falla por FPS a mitad del escalon.
    std::int64_t t = 0;
    int lastLevel = 1;
    bool sawConfirm = false;
    while (!p.IsFinished() && t < 600000) {
        t += 1000;
        CapacitySample s = GoodSample();
        st = p.GetStatus(t);
        if (st.currentLevel != lastLevel) {
            lastLevel = st.currentLevel;
        }
        if (st.phase == CalibrationPlanner::Phase::Confirm) {
            sawConfirm = true;
            // N=1 confirmacion pasa; si intenta confirmar N=2, falla.
            if (st.currentLevel >= 2) s.minFps = 40.0f;
        } else if (st.phase == CalibrationPlanner::Phase::Measure && st.currentLevel == 2) {
            // A los 20 s dentro del escalon falla.
            if (st.phaseProgress01 >= 0.3f) s.minFps = 45.0f;
        }
        p.Observe(t, s);
    }
    st = p.GetStatus(t);
    CHECK(sawConfirm);
    CHECK(st.phase == CalibrationPlanner::Phase::Done);
    CHECK(st.measuredGuests == 1);
    CHECK(p.IsFinished());
    CHECK(!p.Log().empty());
    CHECK(p.GetStatus(t).overallProgress01 >= 0.999);

    // Cancelacion inmediata.
    CalibrationPlanner p2;
    p2.Start(1000, c);
    p2.Cancel();
    CHECK(p2.IsFinished());
    auto cs = p2.GetStatus(2000);
    CHECK(cs.phase == CalibrationPlanner::Phase::Cancelled);
    CHECK(cs.failedMetric == "cancelled");
    CHECK(cs.elapsedMs >= 0);
    // Observaciones posteriores no alteran el estado.
    p2.Observe(3000, GoodSample());
    CHECK(p2.GetStatus(3000).measuredGuests == 0);
}

void TestCalibrationPlannerSuccessAndFailure()
{
    // Todos los niveles buenos: sube hasta maxGuests y confirma 5 min.
    CalibrationPlanner::Config c{};
    c.minGuests = 1;
    c.maxGuests = 3;
    c.warmupSec = 1;
    c.stepSec = 3;
    c.confirmSec = 5;
    CalibrationPlanner p;
    p.Start(0, c);
    std::int64_t t = 0;
    while (!p.IsFinished() && t < 100000) {
        t += 1000;
        p.Observe(t, GoodSample());
    }
    auto st = p.GetStatus(t);
    CHECK(st.phase == CalibrationPlanner::Phase::Done);
    CHECK(st.measuredGuests == 3);
    // 3*(1+2)s + 5s confirmacion = 14s
    CHECK(t >= 14000 && t <= 16000);

    // Falla en N=1: termina Failed sin confirmar.
    CalibrationPlanner p3;
    p3.Start(0, c);
    t = 0;
    while (!p3.IsFinished() && t < 100000) {
        t += 1000;
        CapacitySample s = GoodSample();
        s.availableMemMiB = 100;
        p3.Observe(t, s);
    }
    st = p3.GetStatus(t);
    CHECK(st.phase == CalibrationPlanner::Phase::Failed);
    CHECK(st.failedMetric == "memory");
    CHECK(st.measuredGuests == 0);
}

void TestSelection()
{
    const CapacityThresholds t{};
    CapacityFactors f{};
    f.calibrated = false;
    f.userMaxGuests = 7;
    f.gameMaxPlayers = 8;
    auto r = SelectGuestCount(f, t);
    CHECK(!r.measured);
    CHECK(r.guests == 2);
    CHECK(r.limiting == LimitingFactor::Uncalibrated);

    f.calibrated = true;
    f.cpuCapacity = 5;
    f.ramCapacity = 4;
    f.encoderCapacity = 3;
    f.radioCapacity = 6;
    f.thermalCapacity = 0;
    r = SelectGuestCount(f, t);
    CHECK(r.measured);
    CHECK(r.guests == 3);
    CHECK(r.limiting == LimitingFactor::Encoders);

    // El minimo entre todas las capacidades limita N.
    f.encoderCapacity = 6;
    f.cpuCapacity = 5;
    f.ramCapacity = 4;
    f.radioCapacity = 6;
    f.thermalCapacity = 5;
    r = SelectGuestCount(f, t);
    CHECK(r.guests == 4 && r.limiting == LimitingFactor::Ram);

    f.ramCapacity = 7; f.cpuCapacity = 5; f.radioCapacity = 4; f.thermalCapacity = 6;
    r = SelectGuestCount(f, t);
    CHECK(r.guests == 4 && r.limiting == LimitingFactor::Radio);

    f.radioCapacity = 7; f.cpuCapacity = 5; f.thermalCapacity = 3;
    r = SelectGuestCount(f, t);
    CHECK(r.guests == 3 && r.limiting == LimitingFactor::Thermal);

    f.thermalCapacity = 7; f.cpuCapacity = 2;
    r = SelectGuestCount(f, t);
    CHECK(r.guests == 2 && r.limiting == LimitingFactor::Cpu);

    // Limite del usuario nunca se excede.
    f.cpuCapacity = 7; f.ramCapacity = 7; f.radioCapacity = 7; f.thermalCapacity = 7; f.encoderCapacity = 7;
    f.userMaxGuests = 2;
    r = SelectGuestCount(f, t);
    CHECK(r.guests == 2 && r.limiting == LimitingFactor::UserLimit);
    CHECK(!r.requiresConfirmation);

    // Limite del juego (incluye Host).
    f.userMaxGuests = 7;
    f.gameMaxPlayers = 3;
    r = SelectGuestCount(f, t);
    CHECK(r.guests == 2 && r.limiting == LimitingFactor::GameLimit);

    // Sin encoder hardware: fallback al pipeline actual, no fija N a 0.
    f.gameMaxPlayers = 8;
    f.encoderCapacity = 0;
    f.cpuCapacity = 4; f.ramCapacity = 4; f.radioCapacity = 4; f.thermalCapacity = 4;
    r = SelectGuestCount(f, t);
    CHECK(r.guests == 4);
    CHECK(r.encoderFallbackUsed);
    CHECK(!r.measured || true);
    CHECK(r.measured);

    // Usuario pide mas que lo medido: se marca confirmacion requerida.
    f.userMaxGuests = 7;
    f.cpuCapacity = 3; f.ramCapacity = 6; f.radioCapacity = 6; f.thermalCapacity = 6;
    f.encoderCapacity = 6;
    r = SelectGuestCount(f, t);
    CHECK(r.guests == 3);
    CHECK(r.requiresConfirmation);

    // Calibracion incompleta se trata como no calibrada.
    f.calibrated = true; f.cpuCapacity = 0; f.ramCapacity = 4; f.radioCapacity = 4;
    r = SelectGuestCount(f, t);
    CHECK(!r.measured && r.guests == 2 && r.limiting == LimitingFactor::Uncalibrated);
}

void TestGovernorDegradationOrderAndHysteresis()
{
    GovernorConfig gc{};
    gc.thresholds.windowSec = 3;
    gc.thresholds.slackSec = 300;
    gc.thresholds.evictCooldownSec = 5;
    SessionGovernor g;
    g.Configure(gc);

    GovernorInput in{};
    in.nowMs = 1000;
    in.minFps = 60.0f;
    in.frameP95Ms = 15.0f;
    in.thermalStatus = 0;
    in.encoderQueue = 0;
    in.latencyMs = 10.0f;
    in.lossPercent = 0.0f;
    in.activeGuests = 3;
    in.lowestPrioritySlot = 3;

    auto d = g.Observe(in);
    CHECK(!d.changed && !d.degraded && g.LoadStage() == 0 && g.AcceptsJoins());
    CHECK(g.BitrateKbps() == 2500);
    CHECK(g.EventCount() == 0);

    // Violacion persistente: 3 pasos de carga, luego cierre de entradas, luego expulsion.
    GovernorInput bad = in;
    bad.minFps = 42.0f;
    std::int64_t t = 2000;
    bad.nowMs = t; d = g.Observe(bad);
    CHECK(d.changed && d.event == GovernorEventKind::ResolutionReduced && d.bitrateKbps == 1600 && g.LoadStage() == 1);
    CHECK(d.resolutionLevel == 1);
    bad.nowMs = t + 1000; d = g.Observe(bad);
    CHECK(d.changed && d.event == GovernorEventKind::BitrateReduced && d.bitrateKbps == 1100 && g.LoadStage() == 2);
    bad.nowMs = t + 2000; d = g.Observe(bad);
    CHECK(d.changed && d.event == GovernorEventKind::ResolutionReduced && d.bitrateKbps == 800 && g.LoadStage() == 3);
    bad.nowMs = t + 3000; d = g.Observe(bad);
    CHECK(d.changed && d.event == GovernorEventKind::JoinsClosed && !g.AcceptsJoins());
    // Esperar cooldown de expulsion.
    bad.nowMs = t + 10000; d = g.Observe(bad);
    CHECK(d.changed && d.event == GovernorEventKind::GuestDisconnected);
    CHECK(d.disconnectLowestPriority && d.disconnectSlot == 3);
    CHECK(d.degraded);
    // Dentro del cooldown no expulsa de nuevo.
    bad.nowMs = t + 11000; d = g.Observe(bad);
    CHECK(!d.changed);
    // Eventos siempre con resumen (no degradacion silenciosa).
    for (const auto& ev : g.Events()) {
        CHECK(!ev.summary.empty());
        CHECK(!ev.summaryEs.empty());
    }
    const auto events = g.Events();
    CHECK(events.size() == 5);
    CHECK(!GovernorEventsToJsonLines(events).empty());
    CHECK(GovernorEventsCsvHeader().find("min_fps") != std::string::npos);
    CHECK(GovernorEventsToCsv(events).find("guest_disconnected") != std::string::npos);

    // Histeresis: 5 min de holgura continuos para recuperar.
    GovernorInput good = in;
    good.minFps = 60.0f;
    good.frameP95Ms = 15.0f;
    good.thermalStatus = 0;
    good.latencyMs = 10.0f;
    good.lossPercent = 0.0f;
    // La muestra de 17000 aun esta bajo violacion; con muestras buenas la ventana
    // movil (3 s) se limpia en 16000 y recien entonces empieza a contar la holgura.
    good.nowMs = t + 12000;
    d = g.Observe(good);
    CHECK(!d.changed);
    good.nowMs = t + 13000;
    d = g.Observe(good);
    CHECK(!d.changed);
    good.nowMs = t + 14000; // 16000
    d = g.Observe(good);
    CHECK(!d.changed);
    const std::int64_t startSlack = good.nowMs;
    for (int i = 1; i <= 299; ++i) {
        good.nowMs = startSlack + i * 1000LL;
        d = g.Observe(good);
        CHECK(!d.changed);
    }
    CHECK(g.SlackRemainingMs(startSlack + 299000) > 0);
    // A los 300 s exactos reabre entradas (primer paso inverso) y reinicia holgura.
    good.nowMs = startSlack + 300000;
    d = g.Observe(good);
    CHECK(d.changed && d.event == GovernorEventKind::JoinsReopened);
    CHECK(!d.degraded && g.AcceptsJoins());
    const std::int64_t t2 = good.nowMs;
    // La muestra siguiente (siguiente segundo) inicia la nueva holgura; 300 s no alcanzan
    // hasta completar 300 s continuos contados desde esa muestra.
    for (int i = 1; i <= 300; ++i) {
        good.nowMs = t2 + i * 1000LL;
        d = g.Observe(good);
        CHECK(!d.changed);
    }
    good.nowMs = t2 + 301000;
    d = g.Observe(good);
    CHECK(d.changed && d.event == GovernorEventKind::BitrateRaised);
    CHECK(d.bitrateKbps == 1100 && d.loadStage == 2);
    CHECK(!d.degraded);
    d = g.GetState();
    CHECK(d.acceptJoins && g.AcceptsJoins());
    CHECK(g.LoadStage() == 2);

    // Una muestra no-slack (p.ej. FPS 56.5 < 57) reinicia la holgura.
    GovernorInput mid = good;
    mid.nowMs = good.nowMs + 1000;
    mid.minFps = 56.5f;
    g.Observe(mid);
    CHECK(g.SlackRemainingMs(mid.nowMs) == 300000);
}

void TestGovernorSevereThermalAndOtherMetrics()
{
    GovernorConfig gc{};
    gc.thresholds.windowSec = 1;
    gc.thresholds.slackSec = 10;
    gc.thresholds.evictCooldownSec = 5;
    SessionGovernor g;
    g.Configure(gc);

    GovernorInput in{};
    in.nowMs = 1000;
    in.minFps = 59.0f;
    in.frameP95Ms = 16.0f;
    in.thermalStatus = 3;
    in.activeGuests = 2;
    in.lowestPrioritySlot = 2;
    auto d = g.Observe(in);
    CHECK(d.changed && d.event == GovernorEventKind::ThermalSevere);
    CHECK(!g.AcceptsJoins());
    CHECK(g.LoadStage() == 3);
    CHECK(d.bitrateKbps == 800);
    // Termico severo persistente: tras cooldown expulsa al de menor prioridad.
    in.nowMs = 7000;
    d = g.Observe(in);
    CHECK(d.changed && d.event == GovernorEventKind::GuestDisconnected && d.disconnectSlot == 2);

    // Metricas de red/encoder tambien degradan (sin depender de FPS).
    g.Reset();
    GovernorInput net{};
    net.nowMs = 10000;
    net.minFps = 60.0f;
    net.frameP95Ms = 16.0f;
    net.latencyMs = 200.0f; // > 150
    d = g.Observe(net);
    CHECK(d.changed && g.LoadStage() == 1);
    g.Reset();
    net = {};
    net.nowMs = 10000;
    net.minFps = 60.0f; net.frameP95Ms = 16.0f; net.lossPercent = 6.0f;
    d = g.Observe(net);
    CHECK(d.changed && g.LoadStage() == 1);
    g.Reset();
    net = {};
    net.nowMs = 10000;
    net.minFps = 60.0f; net.frameP95Ms = 16.0f; net.encoderQueue = 9;
    d = g.Observe(net);
    CHECK(d.changed && g.LoadStage() == 1);
    g.Reset();
    net = {};
    net.nowMs = 10000;
    net.minFps = 60.0f; net.frameP95Ms = 16.0f; net.encoderOpenFailures = 1;
    d = g.Observe(net);
    CHECK(d.changed && g.LoadStage() == 1);

    // Modo un jugador: nunca toca nada.
    g.Reset();
    GovernorInput sp{};
    sp.nowMs = 1000;
    sp.singlePlayer = true;
    sp.minFps = 1.0f;
    sp.thermalStatus = 4;
    d = g.Observe(sp);
    CHECK(!d.changed && g.LoadStage() == 0 && g.EventCount() == 0);
}

void TestBenchmarkGate()
{
    BenchmarkGateInput in{};
    in.charging = true;
    in.batteryPercent = 90.0f;
    in.thermalStatus = 0;
    CHECK(CheckBenchmarkGate(in).allowed);

    auto x = in; x.charging = false; x.batteryPercent = 10.0f;
    auto r = CheckBenchmarkGate(x);
    CHECK(!r.allowed && r.reasonCode == "low_battery" && !r.reasonEs.empty() && !r.reasonEn.empty());
    // Bateria baja bloquea incluso si esta cargando.
    x = in; x.charging = true; x.batteryPercent = 15.0f;
    CHECK(!CheckBenchmarkGate(x).allowed);
    x = in; x.batterySaver = true;
    r = CheckBenchmarkGate(x);
    CHECK(!r.allowed && r.reasonCode == "battery_saver");
    x = in; x.thermalStatus = 2;
    r = CheckBenchmarkGate(x);
    CHECK(!r.allowed && r.reasonCode == "thermal");
    x = in; x.thermalStatus = 3;
    CHECK(!CheckBenchmarkGate(x).allowed);
    x = in; x.thermalStatus = 1;
    CHECK(CheckBenchmarkGate(x).allowed);
    x = in; x.singlePlayerActive = true;
    r = CheckBenchmarkGate(x);
    CHECK(!r.allowed && r.reasonCode == "single_player");
    x = in; x.calibrationAlreadyRunning = true;
    r = CheckBenchmarkGate(x);
    CHECK(!r.allowed && r.reasonCode == "busy");
}

void TestHardwareProfileAndCsv()
{
    // El perfil de escritorio/pruebas nunca debe presentarse como medido.
    const HardwareInfo info = DetectHardwareProfile();
    CHECK(!info.measured);
    CHECK(std::string(info.recommendationSource) == "estimated");
    CHECK(info.recommendedMaxGuests >= 1 && info.recommendedMaxGuests <= 7);
    const std::string textEs = FormatRecommendationText(info, true);
    const std::string textEn = FormatRecommendationText(info, false);
    CHECK(textEs.find("Estimado") != std::string::npos);
    CHECK(textEs.find("medida") != std::string::npos);
    CHECK(textEn.find("Estimated") != std::string::npos);
    const std::string header = FormatHardwareCsvHeader();
    CHECK(header.find("device_model") != std::string::npos);
    CHECK(header.find("thermal_headroom") != std::string::npos);
    const std::string row = FormatHardwareCsvRow(info);
    CHECK(row.find("estimated") != std::string::npos);
    CHECK(header.find("core_version") != std::string::npos);
    CHECK(header.find("avc_enc_max_instances") != std::string::npos);

    // Hash completo de ROM: cambios despues de los primeros 64 KiB cambian el hash.
    std::vector<std::uint8_t> romA(128 * 1024, 0x11);
    std::vector<std::uint8_t> romB = romA;
    romB[100 * 1024] ^= 0xFF;
    CHECK(ComputeRomHash(romA.data(), romA.size()) != ComputeRomHash(romB.data(), romB.size()));
    RomHasher streamer;
    streamer.Update(romA.data(), 40000);
    streamer.Update(romA.data() + 40000, romA.size() - 40000);
    CHECK(streamer.Finish() == ComputeRomHash(romA.data(), romA.size()));
}

} // namespace

int main()
{
    TestSampleEvaluation();
    TestFingerprint();
    TestCalibrationRecordJson();
    TestCalibrationPlannerLadderAndConfirm();
    TestCalibrationPlannerSuccessAndFailure();
    TestSelection();
    TestGovernorDegradationOrderAndHysteresis();
    TestGovernorSevereThermalAndOtherMetrics();
    TestBenchmarkGate();
    TestHardwareProfileAndCsv();

    std::printf("capacity_tests: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
