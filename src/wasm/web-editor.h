/*
 * Six Sines
 *
 * A synth with audio rate modulation.
 *
 * Copyright 2024-2025, Paul Walker and Various authors, as described in the github
 * transaction log.
 *
 * This source repo is released under the MIT license, but has
 * GPL3 dependencies, as such the combined work will be
 * released under GPL3.
 *
 * The source code and license are at https://github.com/baconpaul/six-sines
 */

/*
 * The editor of the WCLAP build, module.wasm's side. The editor itself runs in the page (ui.wasm, see wclap/); this
 * class takes its place towards the engine: it applies what the page sends to patchMain and Synth::mainToAudio, and
 * owns draining Synth::audioToMain while the page is open (Synth::editorActive). Frames: web-editor-frames.h.
 *
 * Everything here runs on the main thread, except wantsCallback(), which process() calls. The page is updated from a
 * host timer, or from on_main_thread if the host has no timers.
 *
 * The protocol and the message handling follow open-webclap's port (ports/six-sines/dsp_main.cpp), Copyright 2026
 * André Michelle, MIT license.
 */

#ifndef BACONPAUL_SIX_SINES_WASM_WEB_EDITOR_H
#define BACONPAUL_SIX_SINES_WASM_WEB_EDITOR_H

#include <clap/clap.h>
#include <clap/ext/draft/webview.h>

#include <atomic>
#include <map>
#include <utility>

#include "web-editor-frames.h"

namespace baconpaul::six_sines::webeditor
{
struct WebEditor
{
    // SixSinesEditor::edWidth / edHeight
    static constexpr uint32_t defaultWidth{1048}, defaultHeight{690};
    static constexpr uint32_t updateHz{60};
    static constexpr uint32_t maxAudioFrames{16384};

    explicit WebEditor(Synth &s) : engine(s) {}

    void init(const clap_host *h)
    {
        host = h;
        auto ext = [h](const char *id) { return h->get_extension(h, id); };
        hostWebview = static_cast<const clap_host_webview *>(ext(CLAP_EXT_WEBVIEW));
        hostGui = static_cast<const clap_host_gui *>(ext(CLAP_EXT_GUI));
        hostTimer = static_cast<const clap_host_timer_support *>(ext(CLAP_EXT_TIMER_SUPPORT));
        hostParams = static_cast<const clap_host_params *>(ext(CLAP_EXT_PARAMS));
        hostState = static_cast<const clap_host_state *>(ext(CLAP_EXT_STATE));
    }

    // [audio-thread] true about 60 times a second while an open page depends on on_main_thread for its updates
    bool wantsCallback(uint32_t frames, double sampleRate)
    {
        if (!needsCallbacks.load(std::memory_order_relaxed))
            return false;
        framesSinceCallback += frames;
        if (framesSinceCallback * updateHz < sampleRate)
            return false;
        framesSinceCallback = 0;
        return true;
    }

    // [main-thread] from the timer or on_main_thread
    void update()
    {
        if (!pageOpen)
            return;

        // Build the wavetables patchMain references, nothing to do when they are current. False means a staging slot
        // is still in flight, and the next update retries.
        engine.reconcileWavetables();

        // Drain first, so patchMain is current for a patch sent below. Every message is a value: only the last one per
        // action and id goes out. Displays also skip what the page shows already. A parameter never does: the page may
        // have moved it since.
        std::map<uint64_t, Synth::AudioToMainMsg> latest;
        while (auto m = engine.audioToMain.pop())
        {
            Synth::handleAudioToMainMessage(engine.patchMain, *m);
            if (m->action != Synth::AudioToMainMsg::MTS_POINTER)
                latest[((uint64_t)m->action << 32) | m->paramId] = *m;
        }

        auto rebuild = engine.uiForceRebuild.load();
        if (std::exchange(needsSnapshot, false))
            sendPatch(proto::snapshot);
        else if (rebuild != sentRebuild)
            sendPatch(proto::state);
        sentRebuild = rebuild;

        proto::Writer toMainFrame(toMain);
        toMainFrame.u32(0);
        uint32_t count{0};
        for (const auto &[key, m] : latest)
        {
            if (m.action != Synth::AudioToMainMsg::UPDATE_PARAM)
            {
                const std::pair<float, float> value{m.value, m.value2};
                auto known = shown.find(key);
                if (known != shown.end() && known->second == value)
                    continue;
                shown[key] = value;
            }
            put(toMainFrame, m);
            ++count;
        }
        if (count > 0)
            sendCounted(toMainFrame, count);

        if (engine.audioOutputRing.subscribed())
        {
            proto::Writer audioFrame(audio);
            audioFrame.u32(0);
            uint32_t frames{0};
            while (frames < maxAudioFrames)
            {
                auto p = engine.audioOutputRing.pop();
                if (!p)
                    break;
                audioFrame.f32(p->first);
                audioFrame.f32(p->second);
                ++frames;
            }
            if (frames > 0)
                sendCounted(audioFrame, frames);
        }
    }

    // [main-thread]
    bool receive(const void *data, uint32_t size, bool isActive)
    {
        proto::Reader r(data, size);
        const auto type = r.get<uint8_t>();
        r.get<uint8_t>();
        r.get<uint16_t>();
        if (!r.ok || !hostWebview)
            return false;

        switch (type)
        {
        case proto::hello:
            open();
            break;

        case toAudio:
        {
            auto count = r.get<uint32_t>();
            bool sent{false};
            for (uint32_t i = 0; i < count; ++i)
            {
                auto m = getMainToAudio(r);
                if (!r.ok)
                    break;
                sent = apply(m) || sent;
            }
            // Without processing, params.flush drains the queue
            if (sent && !isActive && hostParams)
                hostParams->request_flush(host);
            break;
        }

        case patchMeta:
        {
            auto macrosBefore = engine.patchMain.macroNames;
            if (applyPatchMeta(r, engine.patchMain, engine.dawStateMain.main))
            {
                if (macrosBefore != engine.patchMain.macroNames && hostParams)
                    hostParams->rescan(host, CLAP_PARAM_RESCAN_INFO);
                engine.reconcileWavetables();
                if (hostState)
                    hostState->mark_dirty(host);
            }
            break;
        }

        case scope:
        {
            const bool on = r.get<uint8_t>() != 0;
            // The audio thread writes to the ring only while it is subscribed, so clear it before that
            if (on && !engine.audioOutputRing.subscribed())
            {
                engine.audioOutputRing.clear();
                engine.audioOutputRing.subscribe();
            }
            else if (!on && engine.audioOutputRing.subscribed())
                engine.audioOutputRing.unsubscribe();
            break;
        }

        case proto::resize:
        {
            auto w = r.get<uint32_t>();
            auto h = r.get<uint32_t>();
            if (r.ok && w > 0 && h > 0 && (w != width || h != height))
            {
                width = w;
                height = h;
                if (hostGui)
                    hostGui->request_resize(host, w, h);
            }
            break;
        }

        default:
            break;
        }
        return true;
    }

    // [main-thread]
    void close()
    {
        if (!std::exchange(pageOpen, false))
            return;
        needsCallbacks = false;
        if (timerId != CLAP_INVALID_ID)
            hostTimer->unregister_timer(host, std::exchange(timerId, CLAP_INVALID_ID));
        if (engine.audioOutputRing.subscribed())
            engine.audioOutputRing.unsubscribe();
        engine.editorActive = false;
        host->request_callback(host); // Synth::onMainThread drains audioToMain again
    }

    bool isTimer(clap_id id) const { return id == timerId; }

    uint32_t width{defaultWidth}, height{defaultHeight};

  private:
    void open()
    {
        // What is still queued is history: the snapshot carries the result
        if (!engine.editorActive.exchange(true))
            engine.drainAudioToMainInto(engine.patchMain);
        pageOpen = true;
        needsSnapshot = true;
        shown.clear();
        if (timerId == CLAP_INVALID_ID &&
            (!hostTimer || !hostTimer->register_timer(host, 1000 / updateHz, &timerId)))
        {
            timerId = CLAP_INVALID_ID;
            needsCallbacks = true;
        }
        update();
    }

    // What the native editor does: write patchMain, push to the engine. True if the message went into the queue.
    bool apply(const Synth::MainToAudioMsg &m)
    {
        using M = Synth::MainToAudioMsg;
        auto &patch = engine.patchMain;
        switch (m.action)
        {
        case M::SET_PARAM:
        case M::SET_PARAM_WITHOUT_NOTIFYING:
        case M::BEGIN_EDIT:
        case M::END_EDIT:
        {
            auto it = patch.paramMap.find(m.paramId);
            if (it == patch.paramMap.end())
                return false; // the engine throws on an unknown id
            if (m.action == M::SET_PARAM || m.action == M::SET_PARAM_WITHOUT_NOTIFYING)
                it->second->value = m.value;
            break;
        }
        case M::SET_WAVETABLE:
            return false; // a staging slot of the page's engine, ours builds its own tables from patchMeta
        case M::SET_AUDIO_DAW_STATE:
            engine.dawStateMain.audio = m.audioDawState;
            break;
        default:
            break;
        }

        engine.mainToAudio.push(m);

        // A preset loaded in the page ends with this. The native preset manager tells the host to re-read here
        // (Synth::sendEntirePatchToAudio).
        if (m.action == M::SEND_POST_LOAD && hostParams)
        {
            hostParams->rescan(host, CLAP_PARAM_RESCAN_VALUES | CLAP_PARAM_RESCAN_TEXT);
            hostParams->rescan(host, CLAP_PARAM_RESCAN_INFO);
        }
        return true;
    }

    void send(const proto::Writer &w) { hostWebview->send(host, w.bytes.data(), (uint32_t)w.bytes.size()); }

    void sendCounted(proto::Writer &w, uint32_t count)
    {
        std::memcpy(w.bytes.data() + 4, &count, sizeof(count));
        send(w);
    }

    void sendPatch(uint8_t type)
    {
        auto state = engine.patchMain.toState(true);
        proto::Writer w(type);
        if (type == proto::snapshot)
        {
            w.u32(0); // no parameter list: the patch carries the values
            w.u32((uint32_t)state.size());
        }
        w.put(state.data(), state.size());
        send(w);
    }

    Synth &engine;
    const clap_host *host{nullptr};
    const clap_host_webview *hostWebview{nullptr};
    const clap_host_gui *hostGui{nullptr};
    const clap_host_timer_support *hostTimer{nullptr};
    const clap_host_params *hostParams{nullptr};
    const clap_host_state *hostState{nullptr};

    bool pageOpen{false}, needsSnapshot{false};
    clap_id timerId{CLAP_INVALID_ID};
    uint32_t sentRebuild{0};
    std::map<uint64_t, std::pair<float, float>> shown;

    std::atomic<bool> needsCallbacks{false};
    double framesSinceCallback{0}; // audio thread
};
} // namespace baconpaul::six_sines::webeditor

#endif
