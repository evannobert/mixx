#pragma once

#include "ui/VibezLikesSync.h"

#include <atomic>
#include <chrono>
#include <functional>
#include <future>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

namespace mixx::vibezanalytics
{
inline constexpr juce::int64 playCooldownSec = 15;
inline constexpr juce::int64 downloadCooldownSec = 86400;
inline constexpr juce::int64 monetizedPerTrackCooldownSec = 900;
inline constexpr int monetizedMaxPerTrackPerDay = 2;
inline constexpr juce::int64 monetizedGlobalMinGapSec = 15;
inline constexpr int monetizedMaxPerHour = 20;
inline constexpr int monetizedMaxPerDay = 60;

inline std::atomic<bool>& shuttingDown()
{
    static std::atomic<bool> flag { false };
    return flag;
}

inline void markShuttingDown()
{
    shuttingDown().store (true, std::memory_order_release);
}

namespace detail
{
inline juce::int64 nowEpochSec()
{
    return juce::Time::currentTimeMillis() / 1000;
}

inline juce::String utcDayKey()
{
    return juce::Time::getCurrentTime().formatted ("%Y-%m-%d");
}

struct LedgerState
{
    std::mutex mutex;
    juce::var root;
    bool loaded = false;
    std::set<juce::String> inFlightMonetized;
    std::set<juce::String> countedInProject;
};

inline LedgerState& ledgerState()
{
    static LedgerState st;
    return st;
}

inline juce::File ledgerFile()
{
    return vibezlikes::rootFolder().getChildFile (".analytics-ledger.json");
}

inline juce::DynamicObject* ensureChildObject (juce::DynamicObject& parent, const juce::String& key)
{
    const auto existing = parent.getProperty (juce::Identifier (key));
    if (auto* obj = existing.getDynamicObject())
        return obj;
    auto* created = new juce::DynamicObject();
    parent.setProperty (juce::Identifier (key), juce::var (created));
    return created;
}

inline juce::DynamicObject* loadUserBucketLocked (LedgerState& st, const juce::String& userKey, bool& loadedNow)
{
    juce::ignoreUnused (loadedNow);
    if (! st.loaded)
    {
        st.loaded = true;
        const auto parsed = juce::JSON::parse (ledgerFile());
        if (parsed.isObject())
            st.root = parsed;
        else
            st.root = juce::var (new juce::DynamicObject());
    }
    auto* rootObj = st.root.getDynamicObject();
    if (rootObj == nullptr)
    {
        rootObj = new juce::DynamicObject();
        st.root = juce::var (rootObj);
    }
    return ensureChildObject (*rootObj, userKey);
}

inline void saveLedgerLocked (const LedgerState& st)
{
    const auto f = ledgerFile();
    f.getParentDirectory().createDirectory();
    f.replaceWithText (juce::JSON::toString (st.root, false));
}

inline juce::Result postFirestoreIncrementDownload (const juce::String& docId, const juce::String& idToken)
{
    if (docId.isEmpty() || idToken.isEmpty())
        return juce::Result::fail ("Missing docId or token");

    auto* incVal = new juce::DynamicObject();
    incVal->setProperty ("integerValue", juce::String ("1"));

    auto* fieldTransform = new juce::DynamicObject();
    fieldTransform->setProperty ("fieldPath", "downloads_count");
    fieldTransform->setProperty ("increment", juce::var (incVal));

    juce::Array<juce::var> transforms;
    transforms.add (juce::var (fieldTransform));

    auto* transformObj = new juce::DynamicObject();
    transformObj->setProperty ("document", "projects/vibez-73/databases/(default)/documents/tracks/" + docId);
    transformObj->setProperty ("fieldTransforms", juce::var (transforms));

    auto* writeObj = new juce::DynamicObject();
    writeObj->setProperty ("transform", juce::var (transformObj));

    juce::Array<juce::var> writes;
    writes.add (juce::var (writeObj));

    auto* body = new juce::DynamicObject();
    body->setProperty ("writes", juce::var (writes));

    juce::var out;
    const juce::String url = "https://firestore.googleapis.com/v1/projects/vibez-73/databases/(default)/documents:commit";
    return vibezapi::postApi (url, idToken, juce::var (body), out);
}

inline void postTrackPlay (const juce::String& slug, const juce::String& token)
{
    if (slug.isEmpty() || shuttingDown().load (std::memory_order_acquire))
        return;
    auto* body = new juce::DynamicObject();
    body->setProperty ("slug", slug);
    juce::var out;
    vibezapi::postApi (vibezapi::apiUrl ("/api/play"), token, juce::var (body), out);
}
} // namespace detail

inline void recordPreviewPlay (const juce::File& file)
{
    if (shuttingDown().load (std::memory_order_acquire) || ! file.isAChildOf (vibezlikes::rootFolder()))
        return;

    const auto info = vibezlikes::lookupLicense (file);
    if (info.slug.isEmpty())
        return;

    const auto sess = vibezapi::loadSession();
    const auto userKey = sess.uid.isNotEmpty() ? sess.uid : juce::String ("anon");
    const auto slugLower = info.slug.toLowerCase();
    const auto now = detail::nowEpochSec();

    {
        auto& st = detail::ledgerState();
        std::lock_guard<std::mutex> lk (st.mutex);
        bool dummy = false;
        auto* userBucket = detail::loadUserBucketLocked (st, userKey, dummy);
        auto* plays = detail::ensureChildObject (*userBucket, "plays");
        const auto prev = (juce::int64) plays->getProperty (juce::Identifier (slugLower));
        if (prev > 0 && now - prev < playCooldownSec)
            return;
        plays->setProperty (juce::Identifier (slugLower), (double) now);
        detail::saveLedgerLocked (st);
    }

    const auto slug = info.slug;
    std::thread ([slug, sess = vibezapi::Session (sess)] () mutable {
        if (sess.signedIn)
            vibezapi::ensureFreshIdToken (sess);
        const auto token = sess.idToken.isNotEmpty() ? sess.idToken : vibezapi::bearerToken (sess);
        detail::postTrackPlay (slug, token);
    }).detach();
}

inline void recordPlaylistInsert (const juce::File& file, const juce::String& projectId,
                                  std::function<bool()> isStillInPlaylist)
{
    if (shuttingDown().load (std::memory_order_acquire) || ! file.isAChildOf (vibezlikes::rootFolder()))
        return;

    const auto info = vibezlikes::lookupLicense (file);
    if (info.slug.isEmpty() || info.locked)
        return;

    const auto sess = vibezapi::loadSession();
    const auto userKey = sess.uid.isNotEmpty() ? sess.uid : juce::String ("anon");
    const auto slugLower = info.slug.toLowerCase();
    const auto streamId = info.docId.isNotEmpty() ? info.docId : info.slug;
    const auto idTok = sess.idToken.isNotEmpty() ? sess.idToken : vibezapi::bearerToken (sess);
    const auto now = detail::nowEpochSec();
    const auto today = detail::utcDayKey();

    const auto inFlightKey = userKey + "|" + slugLower;
    const auto projectKey = projectId.isNotEmpty() ? (userKey + "|" + projectId + "|" + slugLower) : juce::String();

    bool doPlay = false;
    bool doDownload = false;
    bool doMonetized = false;

    {
        auto& st = detail::ledgerState();
        std::lock_guard<std::mutex> lk (st.mutex);
        bool dummy = false;
        auto* userBucket = detail::loadUserBucketLocked (st, userKey, dummy);
        auto* plays = detail::ensureChildObject (*userBucket, "plays");
        auto* downloads = detail::ensureChildObject (*userBucket, "downloads");
        auto* monetized = detail::ensureChildObject (*userBucket, "monetized");

        const auto prevPlay = (juce::int64) plays->getProperty (juce::Identifier (slugLower));
        if (prevPlay <= 0 || now - prevPlay >= playCooldownSec)
        {
            doPlay = true;
            plays->setProperty (juce::Identifier (slugLower), (double) now);
        }

        if (sess.signedIn && idTok.isNotEmpty())
        {
            const auto prevDl = (juce::int64) downloads->getProperty (juce::Identifier (slugLower));
            if (prevDl <= 0 || now - prevDl >= downloadCooldownSec)
            {
                doDownload = true;
                downloads->setProperty (juce::Identifier (slugLower), (double) now);
            }
        }

        const bool notOwnTrack = ! info.own
                                 && (info.authUserId.isEmpty() || sess.uid.isEmpty() || info.authUserId != sess.uid);
        const bool monetizationAllowed = ! info.hasMonetizeFlag || info.monetizeStreams;
        if (sess.signedIn && idTok.isNotEmpty() && notOwnTrack && monetizationAllowed
            && st.inFlightMonetized.count (inFlightKey) == 0
            && (projectKey.isEmpty() || st.countedInProject.count (projectKey) == 0))
        {
            const auto existingMon = monetized->getProperty (juce::Identifier (slugLower));
            juce::int64 lastTrackSec = 0;
            juce::String dayKey;
            int dayCount = 0;
            if (existingMon.isObject())
            {
                lastTrackSec = (juce::int64) existingMon["last"];
                dayKey = existingMon["day"].toString();
                dayCount = (int) existingMon["count"];
            }

            const bool trackCooldownOk = (lastTrackSec <= 0 || now - lastTrackSec >= monetizedPerTrackCooldownSec);
            const bool trackDailyOk = ! (dayKey == today && dayCount >= monetizedMaxPerTrackPerDay);

            juce::Array<juce::var> prunedHistory;
            juce::int64 lastGlobalSec = 0;
            int countLastHour = 0;
            if (auto* histArr = userBucket->getProperty ("monetizedHistory").getArray())
            {
                for (const auto& hv : *histArr)
                {
                    const auto ts = (juce::int64) hv;
                    if (ts > 0 && now - ts < 86400)
                    {
                        prunedHistory.add ((double) ts);
                        if (ts > lastGlobalSec)
                            lastGlobalSec = ts;
                        if (now - ts < 3600)
                            ++countLastHour;
                    }
                }
            }
            userBucket->setProperty ("monetizedHistory", juce::var (prunedHistory));

            const bool globalGapOk = (lastGlobalSec <= 0 || now - lastGlobalSec >= monetizedGlobalMinGapSec);
            const bool hourlyOk = (countLastHour < monetizedMaxPerHour);
            const bool dailyOk = (prunedHistory.size() < monetizedMaxPerDay);

            if (trackCooldownOk && trackDailyOk && globalGapOk && hourlyOk && dailyOk)
            {
                doMonetized = true;
                st.inFlightMonetized.insert (inFlightKey);
                if (projectKey.isNotEmpty())
                    st.countedInProject.insert (projectKey);

                auto* monEntry = new juce::DynamicObject();
                monEntry->setProperty ("last", (double) now);
                monEntry->setProperty ("day", today);
                monEntry->setProperty ("count", (dayKey == today ? dayCount + 1 : 1));
                monetized->setProperty (juce::Identifier (slugLower), juce::var (monEntry));

                prunedHistory.add ((double) now);
                userBucket->setProperty ("monetizedHistory", juce::var (prunedHistory));
            }
        }

        if (doPlay || doDownload || doMonetized)
            detail::saveLedgerLocked (st);
    }

    if (! doPlay && ! doDownload && ! doMonetized)
        return;

    const auto slug = info.slug;
    std::thread ([slug, streamId, sess = vibezapi::Session (sess), inFlightKey, doPlay, doDownload, doMonetized,
                  isStillInPlaylist = std::move (isStillInPlaylist)] () mutable {
        if (sess.signedIn)
            vibezapi::ensureFreshIdToken (sess);
        const auto idTok = sess.idToken.isNotEmpty() ? sess.idToken : vibezapi::bearerToken (sess);
        struct InFlightGuard
        {
            juce::String key;
            bool active = false;
            ~InFlightGuard()
            {
                if (! active)
                    return;
                auto& st = detail::ledgerState();
                std::lock_guard<std::mutex> lk (st.mutex);
                st.inFlightMonetized.erase (key);
            }
        } guard { inFlightKey, doMonetized };

        if (doPlay)
            detail::postTrackPlay (slug, idTok);

        if (doDownload && ! shuttingDown().load (std::memory_order_acquire))
            detail::postFirestoreIncrementDownload (streamId, idTok);

        if (! doMonetized || shuttingDown().load (std::memory_order_acquire))
            return;

        auto* startBody = new juce::DynamicObject();
        startBody->setProperty ("slug", streamId);
        startBody->setProperty ("source", "mixx_playlist");
        juce::var startRes;
        const auto r = vibezapi::postApi (vibezapi::apiUrl ("/api/streams/start"), idTok, juce::var (startBody), startRes);
        if (r.failed() || ! startRes.isObject() || ! (bool) startRes["ok"])
            return;

        const auto playSessionId = startRes["playSessionId"].toString().trim();
        if (playSessionId.isEmpty())
            return;

        const int minSeconds = juce::jlimit (5, 120, startRes["minSeconds"].isVoid() ? 30 : (int) startRes["minSeconds"]);
        const int waitSeconds = minSeconds + 1;
        for (int sec = 0; sec < waitSeconds; ++sec)
        {
            if (shuttingDown().load (std::memory_order_acquire))
                return;
            std::this_thread::sleep_for (std::chrono::seconds (1));
        }

        if (shuttingDown().load (std::memory_order_acquire))
            return;

        if (isStillInPlaylist)
        {
            if (juce::MessageManager::getInstanceWithoutCreating() == nullptr)
                return;
            auto prom = std::make_shared<std::promise<bool>>();
            auto fut = prom->get_future();
            auto answered = std::make_shared<std::atomic<bool>> (false);
            juce::MessageManager::callAsync ([prom, answered, check = isStillInPlaylist] {
                if (! answered->exchange (true))
                {
                    bool present = false;
                    if (! shuttingDown().load (std::memory_order_acquire))
                        present = check();
                    prom->set_value (present);
                }
            });
            if (fut.wait_for (std::chrono::seconds (3)) != std::future_status::ready)
            {
                answered->store (true);
                return;
            }
            if (! fut.get() || shuttingDown().load (std::memory_order_acquire))
                return;
        }

        auto* completeBody = new juce::DynamicObject();
        completeBody->setProperty ("playSessionId", playSessionId);
        completeBody->setProperty ("listenedSeconds", minSeconds);
        completeBody->setProperty ("source", "mixx_playlist");
        juce::var completeRes;
        vibezapi::postApi (vibezapi::apiUrl ("/api/streams/complete"), idTok, juce::var (completeBody), completeRes);
    }).detach();
}
} // namespace mixx::vibezanalytics
