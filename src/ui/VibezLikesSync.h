#pragma once

#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include <atomic>
#include <functional>
#include <mutex>
#include <map>
#include <set>
#include <thread>
#include <vector>

#include "ui/VibezCreateExplorer.h"
#include "ui/VibezSocialPanels.h"

namespace mixx
{
namespace vibezlikes
{

inline juce::String fieldStr (const juce::var& fields, const char* name)
{
    if (! fields.isObject()) return {};
    const auto f = fields[name];
    if (f.isVoid()) return {};
    if (f.isString() || f.isInt() || f.isInt64() || f.isDouble())
        return f.toString();
    if (! f.isObject()) return {};
    if (! f["stringValue"].isVoid()) return f["stringValue"].toString();
    if (! f["timestampValue"].isVoid()) return f["timestampValue"].toString();
    if (! f["integerValue"].isVoid()) return f["integerValue"].toString();
    if (! f["doubleValue"].isVoid()) return f["doubleValue"].toString();
    return {};
}

inline juce::int64 parseIsoMillis (const juce::String& iso)
{
    const auto s = iso.trim();
    if (s.isEmpty()) return 0;
    const auto t = juce::Time::fromISO8601 (s);
    const auto ms = t.toMilliseconds();
    return ms > 0 ? ms : 0;
}

inline juce::String formatTrackFileBase (const juce::String& artist, const juce::String& title,
                                         const juce::String& bpmStr, const juce::String& keyStr)
{
    auto cleanArtist = artist.trim();
    if (cleanArtist.startsWithChar ('@'))
        cleanArtist = cleanArtist.substring (1).trim();
    const auto cleanTitle = title.trim();

    juce::String base;
    if (cleanArtist.isNotEmpty() && cleanTitle.isNotEmpty()
        && ! cleanTitle.startsWithIgnoreCase (cleanArtist + " - "))
        base = cleanArtist + " - " + cleanTitle;
    else
        base = cleanTitle.isNotEmpty() ? cleanTitle : cleanArtist;

    const double bpmVal = bpmStr.trim().getDoubleValue();
    if (bpmVal > 10.0 && bpmVal <= 400.0)
    {
        const auto rounded = juce::String (juce::roundToInt (bpmVal));
        const auto bpmTag = rounded + "bpm";
        if (! base.containsIgnoreCase (bpmTag) && ! base.containsIgnoreCase (rounded + " bpm"))
            base += " " + bpmTag;
    }

    const auto cleanKey = keyStr.trim();
    const auto lowerKey = cleanKey.toLowerCase();
    if (cleanKey.isNotEmpty() && lowerKey != "unknown" && lowerKey != "unknown key"
        && lowerKey != "none" && lowerKey != "n/a")
    {
        if (! base.containsIgnoreCase (cleanKey))
            base += " " + cleanKey;
    }
    return base;
}

inline bool fieldBool (const juce::var& fields, const char* name)
{
    if (! fields.isObject()) return false;
    const auto f = fields[name];
    if (f.isBool()) return (bool) f;
    if (! f.isObject()) return false;
    return (bool) f["booleanValue"];
}

inline bool isDeletedOrRemovedFields (const juce::var& f)
{
    if (! f.isObject()) return true;
    if (fieldBool (f, "deleted") || fieldBool (f, "is_deleted")) return true;
    if (fieldStr (f, "deleted_at").trim().isNotEmpty()) return true;
    const auto vis = fieldStr (f, "visibility").toLowerCase().trim();
    const auto up  = fieldStr (f, "upload_status").toLowerCase().trim();
    const auto mod = fieldStr (f, "moderation_status").toLowerCase().trim();
    if (vis == "deleted" || vis == "removed") return true;
    if (up == "deleted" || up == "removed" || up == "draft" || up == "archived") return true;
    if (mod == "deleted" || mod == "removed" || mod == "hidden" || mod == "suspended" || mod == "banned") return true;
    return false;
}

inline bool isPublicTrackFields (const juce::var& f)
{
    if (isDeletedOrRemovedFields (f)) return false;
    if (fieldBool (f, "is_private") || fieldBool (f, "private")
        || fieldBool (f, "unlisted") || fieldBool (f, "is_unlisted"))
        return false;
    const auto vis = fieldStr (f, "visibility").toLowerCase().trim();
    if (vis.isNotEmpty() && vis != "public")
        return false;
    return true;
}

inline juce::File rootFolder()
{
    auto dir = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                   .getChildFile ("mixx")
                   .getChildFile ("mixx Likes");
    dir.createDirectory();
    for (const char* sub : { "All", "Purchased", "Tracks", "Playlists", "Albums", "EPs", "Collections", "Packs", "Kits" })
        dir.getChildFile (sub).createDirectory();
    return dir;
}

inline juce::String buildTrackUrl (const juce::String& handle, const juce::String& slug)
{
    auto cleanHandle = handle.trim();
    if (cleanHandle.startsWithChar ('@'))
        cleanHandle = cleanHandle.substring (1).trim();
    const auto cleanSlug = slug.trim();
    if (cleanHandle.isNotEmpty() && cleanSlug.isNotEmpty())
        return vibezapi::apiUrl ("/@" + juce::URL::addEscapeChars (cleanHandle, true)
             + "/" + juce::URL::addEscapeChars (cleanSlug, true));
    if (cleanSlug.isNotEmpty())
        return vibezapi::apiUrl ("/" + juce::URL::addEscapeChars (cleanSlug, true));
    return vibezapi::apiBaseUrl();
}

struct LicenseInfo
{
    bool known = false;
    bool purchased = false;
    bool freeDownload = false;
    bool own = false;
    bool locked = false;
    bool monetizeStreams = false;
    bool hasMonetizeFlag = false;
    juce::String title;
    juce::String terms;
    juce::String coverUrl;
    juce::String genre;
    juce::String slug;
    juce::String docId;
    juce::String authUserId;
    juce::String url;
    juce::String trackTitle;
    juce::String trackArtist;
};

inline const juce::var& cachedLicensesJson()
{
    static std::mutex m;
    static juce::Time lastMod;
    static juce::var cached;
    std::lock_guard<std::mutex> lk (m);
    const auto licFile = rootFolder().getChildFile (".licenses.json");
    const auto mod = licFile.getLastModificationTime();
    if (cached.isVoid() || mod != lastMod)
    {
        lastMod = mod;
        cached = juce::JSON::parse (licFile);
    }
    return cached;
}

inline LicenseInfo lookupLicense (const juce::File& file)
{
    LicenseInfo out;
    if (! file.existsAsFile())
        return out;
    const auto vRoot = rootFolder();
    if (! file.isAChildOf (vRoot))
        return out;
    const auto key = file.getFileName().toLowerCase();
    const auto& lic = cachedLicensesJson();
    const auto entry = lic.isObject() ? lic.getProperty (juce::Identifier (key), juce::var()) : juce::var();
    const bool inPurchasedDir = file.isAChildOf (vRoot.getChildFile ("Purchased"));
    if (entry.isObject())
    {
        out.known = true;
        out.title = entry["title"].toString();
        out.terms = entry["terms"].toString();
        out.coverUrl = entry["coverUrl"].toString().trim();
        out.genre = entry["genre"].toString().trim();
        out.slug = entry["slug"].toString().trim();
        out.docId = entry["docId"].toString().trim();
        if (out.docId.isEmpty())
            out.docId = out.slug;
        out.authUserId = entry["authUserId"].toString().trim();
        if (entry.hasProperty ("monetizeStreams"))
        {
            out.hasMonetizeFlag = true;
            out.monetizeStreams = (bool) entry["monetizeStreams"];
        }
        out.url = entry["url"].toString().trim();
        out.trackTitle = entry["trackTitle"].toString().trim();
        out.trackArtist = entry["trackArtist"].toString().trim();
        const auto type = entry["type"].toString().toLowerCase();
        if (inPurchasedDir || type == "purchased")
            out.purchased = true;
        else if (type == "own")
            out.own = true;
        else if (type == "locked")
            out.locked = true;
        else
            out.freeDownload = true;
    }
    else if (inPurchasedDir)
    {
        out.known = true;
        out.purchased = true;
    }
    else
    {
        out.freeDownload = true;
    }
    return out;
}

inline void clearAccountCache()
{
    const auto base = rootFolder();
    for (const char* sub : { "All", "Purchased", "Tracks", "Playlists", "Albums", "EPs", "Collections", "Packs", "Kits" })
    {
        const auto dir = base.getChildFile (sub);
        if (! dir.isDirectory())
            continue;
        for (const auto& entry : juce::RangedDirectoryIterator (dir, false, "*", juce::File::findFilesAndDirectories))
        {
            const auto child = entry.getFile();
            if (child.isDirectory())
                child.deleteRecursively();
            else
                child.deleteFile();
        }
    }

    for (const char* dotFile : { ".rotation.json", ".vibez-recent.json" })
    {
        const auto df = base.getChildFile (dotFile);
        if (df.existsAsFile())
            df.deleteFile();
    }

    std::set<juce::String> genreFiles;
    const auto gRoot = base.getChildFile ("Genres");
    if (gRoot.isDirectory())
        for (const auto& e : juce::RangedDirectoryIterator (gRoot, true, "*", juce::File::findFiles))
            genreFiles.insert (e.getFile().getFileName().toLowerCase());

    const auto licFile = base.getChildFile (".licenses.json");
    if (licFile.existsAsFile())
    {
        auto licVar = juce::JSON::parse (licFile);
        if (auto* licObj = licVar.getDynamicObject())
        {
            bool changed = false;
            std::vector<juce::Identifier> toRemove;
            const auto& props = licObj->getProperties();
            for (int i = 0; i < props.size(); ++i)
            {
                const auto keyId = props.getName (i);
                const auto keyLower = keyId.toString().toLowerCase();
                const auto val = props.getValueAt (i);
                const auto typeStr = val.isObject() ? val["type"].toString().toLowerCase() : juce::String();
                if (genreFiles.count (keyLower) == 0 || typeStr == "own" || typeStr == "purchased")
                    toRemove.push_back (keyId);
            }
            for (const auto& k : toRemove)
            {
                licObj->removeProperty (k);
                changed = true;
            }
            if (changed)
                licFile.replaceWithText (juce::JSON::toString (licVar, false));
        }
    }
}

inline void clearAccountCacheIfPresent()
{
    const auto base = rootFolder();
    bool hasAccountData = base.getChildFile (".rotation.json").existsAsFile()
                          || base.getChildFile (".vibez-recent.json").existsAsFile();
    if (! hasAccountData)
    {
        for (const char* sub : { "All", "Purchased", "Tracks", "Playlists", "Albums", "EPs", "Collections", "Packs", "Kits" })
        {
            const auto dir = base.getChildFile (sub);
            if (dir.isDirectory() && dir.getNumberOfChildFiles (juce::File::findFilesAndDirectories) > 0)
            {
                hasAccountData = true;
                break;
            }
        }
    }
    if (hasAccountData)
        clearAccountCache();
}

inline bool isFileLocked (const juce::File& file, LicenseInfo* outInfo = nullptr)
{
    const auto info = lookupLicense (file);
    if (outInfo != nullptr)
        *outInfo = info;
    return info.locked;
}

inline juce::String defaultLicenseTerms (const juce::String& licId, const juce::String& licTitle,
                                         const juce::String& artist, const juce::String& orderId, bool withStems)
{
    const auto combined = (licId + " " + licTitle).toLowerCase();
    const auto credit = artist.isNotEmpty() ? ("Credit " + artist) : juce::String ("Credit producer");
    const auto ref = orderId.isNotEmpty() ? (" (" + orderId + ")") : juce::String();
    if (combined.contains ("exclusive"))
        return "Exclusive Rights" + ref + " - Full commercial rights & stems included. " + credit + ".";
    if (combined.contains ("unlimited"))
        return "Unlimited Lease" + ref + " - Unlimited streams, sales & distribution" + (withStems ? " + stems. " : ". ") + credit + ".";
    if (combined.contains ("stem") || combined.contains ("trackout") || combined.contains ("track-out") || withStems)
        return "Trackout / Stems Lease" + ref + " - Commercial use with stems included. " + credit + ".";
    if (combined.contains ("wav"))
        return "Non-exclusive WAV Lease" + ref + " - Commercial release per license terms. " + credit + ".";
    return "Non-exclusive " + (licTitle.isNotEmpty() ? licTitle : juce::String ("Lease")) + ref
         + " - Commercial release per license terms. " + credit + ".";
}

inline bool licenseIncludesStems (const juce::String& licenseId, const juce::String& licenseTitle)
{
    const auto combined = (licenseId + " " + licenseTitle).toLowerCase();
    return combined.contains ("exclusive")
        || combined.contains ("stem")
        || combined.contains ("trackout")
        || combined.contains ("track-out")
        || combined.contains ("unlimited")
        || combined.contains ("multitrack")
        || combined.contains ("multi-track")
        || combined.contains ("premium");
}

inline bool downloadIfMissing (const juce::String& urlStr, const juce::File& dest)
{
    if (dest.existsAsFile() && dest.getSize() > 0)
        return true;
    juce::String fullUrl = urlStr.trim();
    if (fullUrl.startsWith ("./"))
        fullUrl = vibezapi::apiUrl ("/" + fullUrl.substring (2));
    else if (fullUrl.startsWith ("/"))
        fullUrl = vibezapi::apiUrl (fullUrl);
    if (! fullUrl.startsWith ("https://") && ! fullUrl.startsWith ("http://"))
        return false;
    int code = 0;
    auto opts = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                    .withConnectionTimeoutMs (20000)
                    .withStatusCode (&code);
    auto stream = juce::URL::createWithoutParsing (fullUrl).createInputStream (opts);
    if (stream == nullptr || code < 200 || code >= 300)
        return false;
    juce::MemoryBlock bytes;
    stream->readIntoMemoryBlock (bytes, 128 * 1024 * 1024);
    if (bytes.getSize() == 0)
        return false;
    dest.getParentDirectory().createDirectory();
    return dest.replaceWithData (bytes.getData(), bytes.getSize());
}

inline juce::String extensionForUrl (const juce::String& url, const juce::String& fallback)
{
    const auto clean = url.upToFirstOccurrenceOf ("?", false, false).toLowerCase();
    for (const char* ext : { ".wav", ".mp3", ".flac", ".m4a", ".ogg", ".zip", ".flp", ".mixx" })
        if (clean.endsWith (ext))
            return ext;
    return fallback;
}

inline bool isOwnTrackForSession (const vibezapi::Session& sess,
                                  const juce::String& ownHandleRaw,
                                  const juce::String& ownLegacyUid,
                                  const juce::String& trackAuthUid,
                                  const juce::String& trackHandleRaw)
{
    if (! sess.signedIn)
        return false;
    const auto tUid = trackAuthUid.trim();
    if (sess.uid.isNotEmpty() && tUid.isNotEmpty() && tUid == sess.uid)
        return true;
    if (ownLegacyUid.isNotEmpty() && tUid.isNotEmpty() && tUid == ownLegacyUid)
        return true;
    auto cleanH = [] (juce::String s) {
        s = s.trim();
        if (s.startsWithChar ('@')) s = s.substring (1).trim();
        return s.toLowerCase();
    };
    const auto ownH = cleanH (ownHandleRaw.isNotEmpty() ? ownHandleRaw : sess.username);
    const auto trH = cleanH (trackHandleRaw);
    if (ownH.isNotEmpty() && trH == ownH)
        return true;
    return false;
}

inline juce::var fetchProfile (const vibezapi::Session& s)
{
    if (s.secret.isNotEmpty())
    {
        juce::var res;
        if (vibezapi::postApi (vibezapi::apiUrl ("/api/mixx/profile"), s.secret, {}, res).wasOk() && res.isObject())
            return res["profile"].isObject() ? res["profile"] : res;
    }
    if (s.uid.isNotEmpty())
    {
        const auto docUrl = "https://firestore.googleapis.com/v1/projects/vibez-73/databases/(default)/documents/profiles/"
                            + juce::URL::addEscapeChars (s.uid.trim(), false);
        juce::var doc;
        if (vibezapi::getApi (docUrl, {}, doc).wasOk() && doc.isObject() && doc["fields"].isObject())
            return doc["fields"];
    }
    return {};
}

inline juce::var unwrapFirestoreValue (const juce::var& v)
{
    if (! v.isObject())
        return v;
    if (! v["stringValue"].isVoid())
        return v["stringValue"].toString();
    if (! v["timestampValue"].isVoid())
        return v["timestampValue"].toString();
    if (! v["booleanValue"].isVoid())
        return (bool) v["booleanValue"];
    if (! v["integerValue"].isVoid())
        return (juce::int64) v["integerValue"].toString().getLargeIntValue();
    if (! v["doubleValue"].isVoid())
        return (double) v["doubleValue"];
    if (! v["nullValue"].isVoid())
        return {};
    if (const auto arrVal = v["arrayValue"]; arrVal.isObject())
    {
        juce::Array<juce::var> out;
        if (auto* items = arrVal["values"].getArray())
            for (const auto& item : *items)
                out.add (unwrapFirestoreValue (item));
        return juce::var (out);
    }
    if (const auto mapVal = v["mapValue"]; mapVal.isObject())
    {
        auto* outObj = new juce::DynamicObject();
        if (auto* mapObj = mapVal["fields"].getDynamicObject())
            for (const auto& kv : mapObj->getProperties())
                outObj->setProperty (kv.name, unwrapFirestoreValue (kv.value));
        return juce::var (outObj);
    }
    if (v["fields"].isObject() || v["createTime"].isString())
    {
        auto* outObj = new juce::DynamicObject();
        if (auto* fieldsObj = v["fields"].getDynamicObject())
            for (const auto& kv : fieldsObj->getProperties())
                outObj->setProperty (kv.name, unwrapFirestoreValue (kv.value));
        if (! outObj->hasProperty ("id") || outObj->getProperty ("id").toString().isEmpty())
        {
            const auto docId = v["name"].toString().fromLastOccurrenceOf ("/", false, false).trim();
            if (docId.isNotEmpty())
                outObj->setProperty ("id", docId);
        }
        return juce::var (outObj);
    }
    return v;
}

inline bool fetchSyncDataFromFirestore (vibezapi::Session& sess, juce::var& outSyncRes)
{
    const auto uid = sess.uid.trim();
    if (uid.isEmpty())
        return false;

    const juce::String fsBase = "https://firestore.googleapis.com/v1/projects/vibez-73/databases/(default)/documents";
    const juce::String docPrefix = "projects/vibez-73/databases/(default)/documents/";
    const bool hasFreshAuth = vibezapi::ensureFreshIdToken (sess);
    const juce::String authTok = hasFreshAuth ? sess.idToken : juce::String();

    auto makeFieldFilter = [] (const juce::String& fieldPath, const juce::String& strVal) {
        auto* fp = new juce::DynamicObject();
        fp->setProperty ("fieldPath", fieldPath);
        auto* val = new juce::DynamicObject();
        val->setProperty ("stringValue", strVal);
        auto* ff = new juce::DynamicObject();
        ff->setProperty ("field", juce::var (fp));
        ff->setProperty ("op", "EQUAL");
        ff->setProperty ("value", juce::var (val));
        auto* whereObj = new juce::DynamicObject();
        whereObj->setProperty ("fieldFilter", juce::var (ff));
        return juce::var (whereObj);
    };

    auto runQuery = [&] (const juce::String& collectionId, bool allDescendants,
                         const juce::String& filterField, const juce::String& filterVal,
                         int limit, bool allowUnauthFallback, juce::var& rowsOut) -> bool {
        auto* fromEntry = new juce::DynamicObject();
        fromEntry->setProperty ("collectionId", collectionId);
        if (allDescendants)
            fromEntry->setProperty ("allDescendants", true);
        juce::Array<juce::var> fromArr;
        fromArr.add (juce::var (fromEntry));

        auto* sq = new juce::DynamicObject();
        sq->setProperty ("from", juce::var (fromArr));
        sq->setProperty ("where", makeFieldFilter (filterField, filterVal));
        if (limit > 0)
            sq->setProperty ("limit", limit);

        auto* body = new juce::DynamicObject();
        body->setProperty ("structuredQuery", juce::var (sq));

        int status = 0;
        if (vibezapi::postApiAny (fsBase + ":runQuery", authTok, juce::var (body), rowsOut, &status).wasOk()
            && rowsOut.isArray())
            return true;
        if (allowUnauthFallback && authTok.isNotEmpty() && (status == 401 || status == 403))
            return vibezapi::postApiAny (fsBase + ":runQuery", {}, juce::var (body), rowsOut, &status).wasOk()
                   && rowsOut.isArray();
        return false;
    };

    auto batchGetDocs = [&] (const juce::String& collection, const std::vector<juce::String>& ids,
                             std::map<juce::String, juce::var>& docsById) {
        for (std::size_t i = 0; i < ids.size(); i += 80)
        {
            juce::Array<juce::var> docPaths;
            const auto end = juce::jmin (ids.size(), i + 80);
            for (std::size_t j = i; j < end; ++j)
            {
                const auto cleanId = ids[j].trim();
                if (cleanId.isNotEmpty() && ! cleanId.containsChar ('/'))
                    docPaths.add (docPrefix + collection + "/" + cleanId);
            }
            if (docPaths.isEmpty())
                continue;
            auto* body = new juce::DynamicObject();
            body->setProperty ("documents", juce::var (docPaths));
            juce::var rows;
            int status = 0;
            bool ok = vibezapi::postApiAny (fsBase + ":batchGet", authTok, juce::var (body), rows, &status).wasOk()
                      && rows.isArray();
            if (! ok && authTok.isNotEmpty() && (status == 401 || status == 403))
                ok = vibezapi::postApiAny (fsBase + ":batchGet", {}, juce::var (body), rows, &status).wasOk()
                     && rows.isArray();
            if (! ok)
                continue;
            if (auto* arr = rows.getArray())
            {
                for (const auto& row : *arr)
                {
                    if (! row.isObject())
                        continue;
                    const auto found = row["found"];
                    if (! found.isObject())
                        continue;
                    const auto docId = found["name"].toString().fromLastOccurrenceOf ("/", false, false).trim();
                    if (docId.isEmpty())
                        continue;
                    docsById[docId] = unwrapFirestoreValue (found);
                }
            }
        }
    };

    juce::var profileVar;
    {
        juce::var doc;
        const auto profUrl = fsBase + "/profiles/" + juce::URL::addEscapeChars (uid, true);
        if (vibezapi::getApi (profUrl, authTok, doc).failed() && authTok.isNotEmpty())
            vibezapi::getApi (profUrl, {}, doc);
        if (doc.isObject() && doc["fields"].isObject())
            profileVar = unwrapFirestoreValue (doc);
    }

    std::set<juce::String> neededTrackSlugs;
    std::set<juce::String> likedPlaylistIds;
    auto collectTrackSlug = [&] (const juce::String& raw) {
        const auto s = raw.trim();
        if (s.isNotEmpty() && ! s.startsWith ("pl:") && ! s.containsChar ('/'))
            neededTrackSlugs.insert (s);
    };

    if (const auto recVar = juce::JSON::parse (rootFolder().getChildFile (".vibez-recent.json")); recVar.isArray())
        for (const auto& rv : *recVar.getArray())
            collectTrackSlug (rv.toString());
    if (profileVar.isObject())
        for (const char* arrKey : { "recent", "recent_tracks", "rotation" })
            if (auto* arr = profileVar[arrKey].getArray())
                for (const auto& rv : *arr)
                    collectTrackSlug (rv.toString());

    juce::Array<juce::var> likesArr;
    bool likesQueryOk = false;
    {
        juce::var rows;
        if (runQuery ("likes", true, "auth_user_id", uid, 0, true, rows))
        {
            likesQueryOk = true;
            if (auto* arr = rows.getArray())
            {
                for (const auto& row : *arr)
                {
                    if (! row.isObject() || ! row["document"].isObject())
                        continue;
                    const auto& rawDoc = row["document"];
                    auto unwrapped = unwrapFirestoreValue (rawDoc);
                    if (! unwrapped.isObject())
                        continue;
                    auto slug = unwrapped["track_slug"].toString().trim();
                    if (slug.isEmpty()) slug = unwrapped["track_id"].toString().trim();
                    if (slug.isEmpty()) slug = unwrapped["slug"].toString().trim();
                    if (slug.isEmpty())
                    {
                        const auto fullName = rawDoc["name"].toString();
                        const auto beforeLikes = fullName.upToLastOccurrenceOf ("/likes/", false, false);
                        if (beforeLikes.isNotEmpty())
                            slug = beforeLikes.fromLastOccurrenceOf ("/", false, false).trim();
                    }
                    if (slug.isEmpty())
                        continue;
                    if (slug.startsWith ("pl:"))
                    {
                        const auto plId = slug.substring (3).trim();
                        if (plId.isNotEmpty())
                            likedPlaylistIds.insert (plId);
                        continue;
                    }
                    if (auto* uObj = unwrapped.getDynamicObject(); uObj != nullptr && ! uObj->hasProperty ("track_slug"))
                        uObj->setProperty ("track_slug", slug);
                    likesArr.add (unwrapped);
                    collectTrackSlug (slug);
                }
            }
        }
    }

    juce::Array<juce::var> ordersArr;
    if (authTok.isNotEmpty())
    {
        juce::var rows;
        if (runQuery ("orders", false, "buyer_uid", uid, 100, false, rows))
        {
            if (auto* arr = rows.getArray())
            {
                for (const auto& row : *arr)
                {
                    if (! row.isObject() || ! row["document"].isObject())
                        continue;
                    const auto unwrapped = unwrapFirestoreValue (row["document"]);
                    if (! unwrapped.isObject())
                        continue;
                    ordersArr.add (unwrapped);
                    if (auto* items = unwrapped["items"].getArray())
                    {
                        for (const auto& item : *items)
                        {
                            if (! item.isObject())
                                continue;
                            collectTrackSlug (item["slug"].toString());
                            if (auto* pts = item["playlist_tracks"].getArray())
                                for (const auto& pt : *pts)
                                    if (pt.isObject())
                                        collectTrackSlug (pt["slug"].toString());
                        }
                    }
                }
            }
        }
    }

    juce::Array<juce::var> playlistsArr;
    std::set<juce::String> seenPlaylistIds;
    auto pushPlaylist = [&] (const juce::var& pl) {
        if (! pl.isObject())
            return;
        auto id = pl["id"].toString().trim();
        if (id.isEmpty())
            id = pl["slug"].toString().trim();
        if (id.isEmpty())
            id = pl["title"].toString().trim();
        if (id.isNotEmpty() && ! seenPlaylistIds.insert (id).second)
            return;
        playlistsArr.add (pl);
        for (const char* key : { "track_slugs", "tracks" })
            if (auto* arr = pl[key].getArray())
                for (const auto& v : *arr)
                    collectTrackSlug (v.isString() ? v.toString() : v["slug"].toString());
    };
    {
        juce::var rows;
        if (runQuery ("playlists", false, "auth_user_id", uid, 100, true, rows))
        {
            if (auto* arr = rows.getArray())
                for (const auto& row : *arr)
                    if (row.isObject() && row["document"].isObject())
                        pushPlaylist (unwrapFirestoreValue (row["document"]));
        }
    }
    if (! likedPlaylistIds.empty())
    {
        std::vector<juce::String> plIds (likedPlaylistIds.begin(), likedPlaylistIds.end());
        std::map<juce::String, juce::var> likedPls;
        batchGetDocs ("playlists", plIds, likedPls);
        for (const auto& [_, plDoc] : likedPls)
            pushPlaylist (plDoc);
    }

    auto* tracksObj = new juce::DynamicObject();
    if (! neededTrackSlugs.empty())
    {
        std::vector<juce::String> slugList (neededTrackSlugs.begin(), neededTrackSlugs.end());
        std::map<juce::String, juce::var> tracksBySlug;
        batchGetDocs ("tracks", slugList, tracksBySlug);
        for (const auto& [sl, trDoc] : tracksBySlug)
            tracksObj->setProperty (juce::Identifier (sl), trDoc);
    }

    if (! likesQueryOk && ordersArr.isEmpty() && playlistsArr.isEmpty() && tracksObj->getProperties().isEmpty())
        return false;

    auto* resObj = new juce::DynamicObject();
    if (profileVar.isObject())
        resObj->setProperty ("profile", profileVar);
    resObj->setProperty ("likes", juce::var (likesArr));
    resObj->setProperty ("orders", juce::var (ordersArr));
    resObj->setProperty ("playlists", juce::var (playlistsArr));
    resObj->setProperty ("tracks", juce::var (tracksObj));
    outSyncRes = juce::var (resObj);
    return true;
}

// Syncs user's vibez.audio Likes & Purchased tracks/playlists into ~/Documents/mixx/mixx Likes/
// - Subfolders match the vibez Likes page: All, Tracks, Playlists, Albums, EPs, Collections
// - Only includes posts/tracks/playlists available for free download OR purchased by the user
// - Only includes stems if the user bought a license that includes stems for delivery (e.g. Exclusive, Unlimited, Stems/Trackout)
inline void syncAsync (std::function<void()> onDone)
{
    auto sess = vibezapi::loadSession();
    rootFolder(); // ensure folder structure exists immediately
    const auto token = vibezapi::bearerToken (sess);
    if (! sess.signedIn || (token.isEmpty() && sess.uid.isEmpty()))
        return;

    struct SyncState
    {
        std::mutex mtx;
        bool inFlight = false;
        std::vector<std::function<void()>> waiters;
    };
    static SyncState syncState;
    {
        std::lock_guard<std::mutex> lk (syncState.mtx);
        if (onDone)
            syncState.waiters.push_back (std::move (onDone));
        if (syncState.inFlight)
            return;
        syncState.inFlight = true;
    }

    std::thread ([sess = std::move (sess), token] () mutable {
        struct InFlightReset
        {
            SyncState& st;
            ~InFlightReset()
            {
                std::lock_guard<std::mutex> lk (st.mtx);
                st.inFlight = false;
                st.waiters.clear();
            }
        } resetGuard { syncState };

        auto notifyWaiters = [&] (bool finalPass) {
            std::vector<std::function<void()>> cbs;
            {
                std::lock_guard<std::mutex> lk (syncState.mtx);
                if (finalPass)
                {
                    cbs = std::move (syncState.waiters);
                    syncState.waiters.clear();
                }
                else
                {
                    cbs = syncState.waiters;
                }
            }
            for (auto& cb : cbs)
                if (cb)
                    juce::MessageManager::callAsync (cb);
        };

        const auto base = rootFolder();
        const auto allDir = base.getChildFile ("All");
        const auto tracksDir = base.getChildFile ("Tracks");
        const auto playlistsDir = base.getChildFile ("Playlists");
        const auto albumsDir = base.getChildFile ("Albums");
        const auto epsDir = base.getChildFile ("EPs");
        const auto collectionsDir = base.getChildFile ("Collections");

        juce::var syncRes;
        bool gotSync = false;
        if (sess.secret.isNotEmpty() && token.isNotEmpty())
            gotSync = vibezapi::postApi (vibezapi::apiUrl ("/api/mixx/likes/sync"), token, {}, syncRes).wasOk() && syncRes.isObject();
        if (! gotSync)
            gotSync = fetchSyncDataFromFirestore (sess, syncRes) && syncRes.isObject();
        if (! gotSync)
            return;

        // 1. User's paid orders
        struct EmbeddedTrack { juce::String slug, title, artist, audioUrl; };
        struct PurchaseInfo
        {
            bool bought = false;
            bool withStems = false;
            juce::String title, artist, sellerUid, audioUrl, stemsUrl, coverUrl, licenseId, licenseTitle, orderId;
            std::vector<EmbeddedTrack> playlistTracks;
        };
        std::map<juce::String, PurchaseInfo> purchased;
        if (auto* orderDocs = syncRes["orders"].getArray())
        {
            int ordIdx = 0;
            for (const auto& ord : *orderDocs)
            {
                ++ordIdx;
                const auto status = fieldStr (ord, "status").toLowerCase().trim();
                if (status.isNotEmpty() && status != "paid" && status != "completed" && status != "succeeded")
                    continue;
                if (auto* arr = ord["items"].getArray())
                {
                    int itemIdx = 0;
                    for (const auto& mf : *arr)
                    {
                        ++itemIdx;
                        auto slug = fieldStr (mf, "slug");
                        if (slug.isEmpty())
                            slug = "order-" + juce::String (ordIdx) + "-" + juce::String (itemIdx);
                        const auto licId = fieldStr (mf, "license_id").isNotEmpty() ? fieldStr (mf, "license_id") : fieldStr (mf, "licenseId");
                        const auto licTitle = fieldStr (mf, "license_title").isNotEmpty() ? fieldStr (mf, "license_title") : fieldStr (mf, "licenseTitle");
                        auto& p = purchased[slug];
                        p.bought = true;
                        if (licenseIncludesStems (licId, licTitle) || fieldBool (mf, "includes_stems"))
                            p.withStems = true;
                        if (p.licenseId.isEmpty()) p.licenseId = licId;
                        if (p.licenseTitle.isEmpty()) p.licenseTitle = licTitle;
                        if (p.orderId.isEmpty()) p.orderId = fieldStr (ord, "id");
                        if (p.title.isEmpty()) p.title = fieldStr (mf, "title");
                        if (p.artist.isEmpty()) p.artist = fieldStr (mf, "artist");
                        if (p.sellerUid.isEmpty()) p.sellerUid = fieldStr (mf, "seller_uid");
                        if (p.audioUrl.isEmpty()) p.audioUrl = fieldStr (mf, "audio_url");
                        if (p.audioUrl.isEmpty()) p.audioUrl = fieldStr (mf, "preview_url");
                        if (p.stemsUrl.isEmpty()) p.stemsUrl = fieldStr (mf, "stems_url");
                        if (p.coverUrl.isEmpty()) p.coverUrl = fieldStr (mf, "cover_url");
                        if (p.coverUrl.isEmpty()) p.coverUrl = fieldStr (mf, "cover_art_url");
                        if (p.coverUrl.isEmpty()) p.coverUrl = fieldStr (mf, "cover");
                        if (auto* pts = mf["playlist_tracks"].getArray())
                        {
                            for (const auto& ptf : *pts)
                            {
                                const auto pUrl = fieldStr (ptf, "audio_url");
                                if (pUrl.isEmpty()) continue;
                                EmbeddedTrack et;
                                et.slug = fieldStr (ptf, "slug");
                                et.title = fieldStr (ptf, "title");
                                et.artist = fieldStr (ptf, "artist").isNotEmpty() ? fieldStr (ptf, "artist") : p.artist;
                                et.audioUrl = pUrl;
                                p.playlistTracks.push_back (std::move (et));
                            }
                        }
                    }
                }
            }
        }

        // 2. User's liked track slugs
        struct LikedEntry { juce::String slug; juce::int64 ts = 0; };
        std::vector<LikedEntry> likedEntries;
        std::set<juce::String> likedSlugs;
        bool likesQueryOk = false;
        if (auto* likeDocs = syncRes["likes"].getArray())
        {
            likesQueryOk = true;
            for (const auto& lf : *likeDocs)
            {
                auto slug = lf.isString() ? lf.toString() : fieldStr (lf, "track_slug");
                if (slug.isEmpty()) slug = fieldStr (lf, "track_id");
                if (slug.isEmpty()) slug = fieldStr (lf, "slug");
                if (slug.isEmpty()) continue;
                auto ts = parseIsoMillis (fieldStr (lf, "inserted_at"));
                if (ts == 0) ts = parseIsoMillis (fieldStr (lf, "created_at"));
                if (ts == 0) ts = parseIsoMillis (fieldStr (lf, "updated_at"));
                likedEntries.push_back ({ slug, ts });
                likedSlugs.insert (slug);
            }
            std::stable_sort (likedEntries.begin(), likedEntries.end(), [] (const LikedEntry& a, const LikedEntry& b) {
                return a.ts > b.ts;
            });
        }

        // Union of liked slugs + purchased slugs
        std::set<juce::String> allSlugs = likedSlugs;
        for (const auto& [slug, _] : purchased)
            allSlugs.insert (slug);

        // Also include any recent plays synced from the vibez.audio webview (.vibez-recent.json)
        juce::StringArray recentSlugs;
        {
            const auto recVar = juce::JSON::parse (base.getChildFile (".vibez-recent.json"));
            if (auto* arr = recVar.getArray())
                for (const auto& v : *arr)
                    if (const auto s = v.toString().trim(); s.isNotEmpty())
                    {
                        recentSlugs.addIfNotAlreadyThere (s);
                        allSlugs.insert (s);
                    }
        }

        juce::String ownHandle, ownLegacyUid;
        if (const auto mf = syncRes["profile"]; mf.isObject())
        {
            ownHandle = fieldStr (mf, "handle").trim();
            if (ownHandle.isEmpty()) ownHandle = fieldStr (mf, "username").trim();
            ownLegacyUid = fieldStr (mf, "legacy_auth_user_id").trim();
            for (const char* arrKey : { "recent", "recent_tracks", "rotation" })
                if (auto* arr = mf[arrKey].getArray())
                    for (const auto& v : *arr)
                        if (const auto s = v.toString().trim(); s.isNotEmpty())
                        {
                            recentSlugs.addIfNotAlreadyThere (s);
                            allSlugs.insert (s);
                        }
        }

        struct TrackData
        {
            juce::String slug, docId, title, authUserId, displayName, legacyHandle, audioUrl, stemsUrl, stemsName, coverUrl, paletteStart, paletteEnd, genre, bpm, musicalKey;
            juce::StringArray tags;
            bool isPrivate = false;
            bool freeDownload = false;
            bool monetizeStreams = false;
            bool isOwnTrack = false;
            bool bought = false;
            bool boughtWithStems = false;
            juce::String licenseId, licenseTitle, orderId;
        };
        std::map<juce::String, TrackData> trackCache;

        if (auto* tracksBySlug = syncRes["tracks"].getDynamicObject())
        {
            for (const auto& kv : tracksBySlug->getProperties())
            {
                const auto slug = kv.name.toString();
                const auto f = kv.value;
                if (! f.isObject() || isDeletedOrRemovedFields (f))
                    continue;
                TrackData td;
                td.slug = slug;
                td.docId = fieldStr (f, "id").trim();
                if (td.docId.isEmpty())
                    td.docId = slug;
                td.title = fieldStr (f, "title").isNotEmpty() ? fieldStr (f, "title") : slug;
                td.authUserId = fieldStr (f, "auth_user_id").trim();
                const auto artistName = fieldStr (f, "artist_name").trim();
                auto rawHandle = fieldStr (f, "artist_handle").trim();
                if (rawHandle.isEmpty()) rawHandle = fieldStr (f, "handle").trim();
                if (rawHandle.isEmpty()) rawHandle = fieldStr (f, "username").trim();
                td.legacyHandle = rawHandle.startsWithChar ('@') ? rawHandle.substring (1) : rawHandle;
                td.isOwnTrack = isOwnTrackForSession (sess, ownHandle, ownLegacyUid, td.authUserId, td.legacyHandle);
                const bool trackIsPublic = isPublicTrackFields (f);
                const auto pit = purchased.find (slug);
                const bool isBought = (pit != purchased.end() && pit->second.bought);
                if (! trackIsPublic && ! td.isOwnTrack && ! isBought)
                    continue;
                td.displayName = artistName.isNotEmpty() ? artistName : td.legacyHandle;
                td.audioUrl = fieldStr (f, "preview_url");
                if (td.audioUrl.isEmpty()) td.audioUrl = fieldStr (f, "audio_url");
                if (td.audioUrl.isEmpty()) td.audioUrl = fieldStr (f, "mp3_url");
                if (td.audioUrl.isEmpty()) td.audioUrl = fieldStr (f, "demo_url");
                td.stemsUrl = fieldStr (f, "stems_url");
                td.stemsName = fieldStr (f, "stems_name");
                td.genre = fieldStr (f, "genre").trim();
                if (td.genre.isEmpty()) td.genre = fieldStr (f, "music_genre").trim();
                if (td.genre.isEmpty()) td.genre = fieldStr (f, "category").trim();
                td.isPrivate = ! trackIsPublic;
                if (auto* ta = f["tags"].getArray())
                    for (const auto& tv : *ta)
                        if (auto sVal = tv.toString().trim(); sVal.isNotEmpty())
                            td.tags.add (sVal.toLowerCase());
                td.bpm = fieldStr (f, "bpm").trim();
                td.musicalKey = fieldStr (f, "musical_key").trim();
                if (td.musicalKey.isEmpty()) td.musicalKey = fieldStr (f, "key").trim();
                td.coverUrl = fieldStr (f, "cover_url");
                if (td.coverUrl.isEmpty()) td.coverUrl = fieldStr (f, "cover_art_url");
                if (td.coverUrl.isEmpty()) td.coverUrl = fieldStr (f, "cover");
                td.paletteStart = fieldStr (f, "palette_start").trim();
                td.paletteEnd = fieldStr (f, "palette_end").trim();
                td.freeDownload = fieldBool (f, "free_download") || fieldBool (f, "allow_downloads");
                td.monetizeStreams = fieldBool (f, "monetize_streams");
                if (pit != purchased.end())
                {
                    td.bought = pit->second.bought;
                    td.boughtWithStems = pit->second.withStems;
                    td.licenseId = pit->second.licenseId;
                    td.licenseTitle = pit->second.licenseTitle;
                    td.orderId = pit->second.orderId;
                    if (td.audioUrl.isEmpty()) td.audioUrl = pit->second.audioUrl;
                    if (td.stemsUrl.isEmpty()) td.stemsUrl = pit->second.stemsUrl;
                    if (td.coverUrl.isEmpty()) td.coverUrl = pit->second.coverUrl;
                    if (td.displayName.isEmpty()) td.displayName = pit->second.artist;
                }
                trackCache.emplace (slug, std::move (td));
            }
        }

        auto ensureTrack = [&] (const juce::String& slug) -> const TrackData* {
            if (auto it = trackCache.find (slug); it != trackCache.end())
                return &it->second;
            const auto pit = purchased.find (slug);
            if (pit != purchased.end() && pit->second.bought && pit->second.audioUrl.isNotEmpty())
            {
                TrackData td;
                td.slug = slug;
                td.title = pit->second.title.isNotEmpty() ? pit->second.title : slug;
                td.authUserId = pit->second.sellerUid;
                td.displayName = pit->second.artist;
                td.audioUrl = pit->second.audioUrl;
                td.stemsUrl = pit->second.stemsUrl;
                td.coverUrl = pit->second.coverUrl;
                td.bought = true;
                td.boughtWithStems = pit->second.withStems;
                td.licenseId = pit->second.licenseId;
                td.licenseTitle = pit->second.licenseTitle;
                td.orderId = pit->second.orderId;
                auto [ins, ok] = trackCache.emplace (slug, std::move (td));
                return &ins->second;
            }
            return nullptr;
        };

        std::map<juce::String, juce::File> downloadedAudio, downloadedStems;
        auto* licenseMetaObj = new juce::DynamicObject();
        juce::var licenseMetaVar (licenseMetaObj);
        auto recordLicenseMeta = [&] (const juce::String& fileName, const TrackData& td) {
            auto* info = new juce::DynamicObject();
            if (td.bought)
            {
                const auto licTitle = td.licenseTitle.isNotEmpty() ? td.licenseTitle : juce::String ("Purchased License");
                info->setProperty ("type", "purchased");
                info->setProperty ("title", licTitle);
                info->setProperty ("orderId", td.orderId);
                info->setProperty ("terms", defaultLicenseTerms (td.licenseId, licTitle, td.displayName, td.orderId, td.boughtWithStems));
            }
            else if (td.isOwnTrack)
            {
                info->setProperty ("type", "own");
                info->setProperty ("title", "Your Track");
                info->setProperty ("terms", "Uploaded by you - Full rights & commercial use.");
            }
            else if (td.freeDownload)
            {
                const auto credit = td.displayName.isNotEmpty() ? ("Credit " + td.displayName + ".") : juce::String ("Credit producer.");
                info->setProperty ("type", "free");
                info->setProperty ("title", "Free Download");
                info->setProperty ("terms", "Non-profit / demo use only. " + credit + " Purchase a license on vibez for commercial release.");
            }
            else
            {
                const auto artistLabel = td.displayName.isNotEmpty() ? td.displayName : juce::String ("the producer");
                info->setProperty ("type", "locked");
                info->setProperty ("title", "Purchase Required");
                info->setProperty ("terms", "Preview only. Purchase a license from " + artistLabel + " on vibez to drag into your project.");
            }
            if (td.title.isNotEmpty()) info->setProperty ("trackTitle", td.title);
            if (td.displayName.isNotEmpty()) info->setProperty ("trackArtist", td.displayName);
            if (td.coverUrl.isNotEmpty()) info->setProperty ("coverUrl", td.coverUrl);
            if (td.paletteStart.isNotEmpty()) info->setProperty ("paletteStart", td.paletteStart);
            if (td.paletteEnd.isNotEmpty()) info->setProperty ("paletteEnd", td.paletteEnd);
            if (td.genre.isNotEmpty()) info->setProperty ("genre", td.genre);
            {
                juce::Array<juce::var> tagArr;
                std::set<juce::String> seenTags;
                auto addTag = [&] (juce::String t) {
                    t = t.trim().toLowerCase().trimCharactersAtStart ("#").trim();
                    if (t.isEmpty() || t == "vibez" || t == "mixx") return;
                    t = "#" + t;
                    if (seenTags.insert (t).second)
                        tagArr.add (t);
                };
                if (td.genre.isNotEmpty()) addTag (td.genre);
                for (const auto& t : td.tags) addTag (t);
                if (! tagArr.isEmpty()) info->setProperty ("tags", juce::var (tagArr));
            }
            if (td.slug.isNotEmpty()) info->setProperty ("slug", td.slug);
            const auto docId = td.docId.isNotEmpty() ? td.docId : td.slug;
            if (docId.isNotEmpty()) info->setProperty ("docId", docId);
            if (td.authUserId.isNotEmpty()) info->setProperty ("authUserId", td.authUserId);
            info->setProperty ("monetizeStreams", td.monetizeStreams);
            info->setProperty ("url", buildTrackUrl (td.legacyHandle, td.slug));
            licenseMetaObj->setProperty (fileName.toLowerCase(), juce::var (info));
        };
        auto placeTrackInto = [&] (const TrackData& td, const juce::File& targetDir) -> bool {
            // Sync all tracks for previewing; non-free / unpurchased tracks are marked "locked" in .licenses.json
            // and gated with a purchase prompt if the user tries to drag/insert them into a project.
            const auto displayBase = formatTrackFileBase (td.displayName, td.title, td.bpm, td.musicalKey);
            const auto safeBase = juce::File::createLegalFileName (displayBase);
            const auto legacyDisplayBase = juce::File::createLegalFileName (td.displayName.isNotEmpty() ? (td.displayName + " - " + td.title) : td.title);
            const auto legacyTitleBase = juce::File::createLegalFileName (td.title);
            const auto legacyHandleBase = td.legacyHandle.isNotEmpty()
                                              ? juce::File::createLegalFileName (td.legacyHandle + " - " + td.title)
                                              : juce::String();
            auto tryMigrate = [&] (const juce::File& target, const juce::String& suffix) {
                if (target.existsAsFile()) return;
                for (const auto& oldBase : { legacyDisplayBase, legacyHandleBase, legacyTitleBase })
                {
                    if (oldBase.isEmpty() || oldBase == safeBase) continue;
                    const auto oldFile = targetDir.getChildFile (oldBase + suffix);
                    if (oldFile.existsAsFile() && oldFile.getSize() > 0)
                    {
                        oldFile.moveFileTo (target);
                        return;
                    }
                }
            };
            bool any = false;
            if (td.audioUrl.isNotEmpty())
            {
                const auto ext = extensionForUrl (td.audioUrl, ".mp3");
                const auto audioFile = targetDir.getChildFile (safeBase + ext);
                tryMigrate (audioFile, ext);
                if (audioFile.existsAsFile() && audioFile.getSize() > 0)
                {
                    downloadedAudio[td.slug] = audioFile;
                    any = true;
                }
                else if (auto it = downloadedAudio.find (td.slug); it != downloadedAudio.end() && it->second.existsAsFile())
                {
                    targetDir.createDirectory();
                    if (it->second.copyFileTo (audioFile))
                        any = true;
                }
                else if (downloadIfMissing (td.audioUrl, audioFile))
                {
                    downloadedAudio[td.slug] = audioFile;
                    any = true;
                }
            }
            // Include stems if user bought a stems license OR owns the track
            if ((td.boughtWithStems || td.isOwnTrack) && td.stemsUrl.isNotEmpty())
            {
                const auto stemExt = extensionForUrl (td.stemsUrl, ".zip");
                const auto stemsFile = targetDir.getChildFile (safeBase + " [Stems]" + stemExt);
                tryMigrate (stemsFile, " [Stems]" + stemExt);
                if (stemsFile.existsAsFile() && stemsFile.getSize() > 0)
                {
                    downloadedStems[td.slug] = stemsFile;
                    any = true;
                }
                else if (auto it = downloadedStems.find (td.slug); it != downloadedStems.end() && it->second.existsAsFile())
                {
                    targetDir.createDirectory();
                    if (it->second.copyFileTo (stemsFile))
                        any = true;
                }
                else if (downloadIfMissing (td.stemsUrl, stemsFile))
                {
                    downloadedStems[td.slug] = stemsFile;
                    any = true;
                }
            }
            if (any && td.audioUrl.isNotEmpty())
            {
                const auto ext = extensionForUrl (td.audioUrl, ".mp3");
                recordLicenseMeta (safeBase + ext, td);
            }
            return any;
        };

        const auto purchasedDir = rootFolder().getChildFile ("Purchased");
        purchasedDir.createDirectory();
        std::set<juce::String> validTrackNames, validAllNames;
        auto trackPlacedName = [] (const TrackData& td) -> juce::String {
            const auto displayBase = formatTrackFileBase (td.displayName, td.title, td.bpm, td.musicalKey);
            const auto safeBase = juce::File::createLegalFileName (displayBase);
            const auto ext = extensionForUrl (td.audioUrl, ".mp3");
            return (safeBase + ext).toLowerCase();
        };

        auto flushLicensesJson = [&] (bool finalPass, bool& changedFlag) {
            const auto licFile = base.getChildFile (".licenses.json");
            auto* mergedObj = new juce::DynamicObject();
            for (const auto& kv : licenseMetaObj->getProperties())
                mergedObj->setProperty (kv.name, kv.value);

            auto existing = juce::JSON::parse (licFile);
            if (auto* exObj = existing.getDynamicObject())
            {
                const auto gRoot = base.getChildFile ("Genres");
                std::set<juce::String> preservedFiles;
                std::vector<juce::File> preserveDirs = { purchasedDir, gRoot };
                if (! finalPass)
                {
                    preserveDirs.push_back (allDir);
                    preserveDirs.push_back (tracksDir);
                }
                for (const auto& dir : preserveDirs)
                    if (dir.isDirectory())
                        for (const auto& e : juce::RangedDirectoryIterator (dir, true, "*", juce::File::findFiles))
                            preservedFiles.insert (e.getFile().getFileName().toLowerCase());
                for (const auto& kv : exObj->getProperties())
                    if (! mergedObj->hasProperty (kv.name) && preservedFiles.count (kv.name.toString().toLowerCase()) > 0)
                        mergedObj->setProperty (kv.name, kv.value);
            }
            const juce::var metaVar (mergedObj);
            const auto jsonText = juce::JSON::toString (metaVar, false);
            if (licFile.loadFileAsString() != jsonText)
            {
                licFile.replaceWithText (jsonText);
                changedFlag = true;
            }
        };

        auto flushRotationJson = [&] (bool& changedFlag) {
            juce::Array<juce::var> rotFilesArr;
            juce::Array<juce::var> rotSlugsArr;
            std::set<juce::String> seenRotSlugs;
            auto pushRotSlug = [&] (const juce::String& slug, bool requirePublic) {
                if (slug.isEmpty() || ! seenRotSlugs.insert (slug).second)
                    return;
                auto it = trackCache.find (slug);
                if (it == trackCache.end())
                    return;
                if (requirePublic && it->second.isPrivate)
                    return;
                auto df = downloadedAudio.find (slug);
                if (df == downloadedAudio.end() || ! df->second.existsAsFile())
                    return;
                rotFilesArr.add (df->second.getFileName());
                rotSlugsArr.add (slug);
            };
            for (const auto& s : recentSlugs)
                pushRotSlug (s, true);
            for (const auto& le : likedEntries)
                pushRotSlug (le.slug, true);
            for (const auto& [slug, _] : purchased)
                pushRotSlug (slug, false);
            for (const auto& le : likedEntries)
                pushRotSlug (le.slug, false);

            // Genre affinity strictly from the user's liked / recent / purchased tracks
            auto* likedGenresObj = new juce::DynamicObject();
            std::map<juce::String, int> gCounts;
            auto countTrackGenres = [&] (const TrackData& td, int weight) {
                if (td.genre.isNotEmpty())
                    gCounts[td.genre.toLowerCase().trim()] += weight;
                for (const auto& tag : td.tags)
                {
                    const auto clean = tag.trimCharactersAtStart ("#").trim();
                    if (clean.isNotEmpty())
                        gCounts[clean] += 1;
                }
            };
            for (const auto& le : likedEntries)
                if (auto it = trackCache.find (le.slug); it != trackCache.end())
                    countTrackGenres (it->second, 3);
            for (const auto& s : recentSlugs)
                if (auto it = trackCache.find (s); it != trackCache.end())
                    countTrackGenres (it->second, 2);
            for (const auto& [slug, _] : purchased)
                if (auto it = trackCache.find (slug); it != trackCache.end())
                    countTrackGenres (it->second, 2);
            for (const auto& [gk, gv] : gCounts)
                likedGenresObj->setProperty (juce::Identifier (gk), gv);

            auto* rotRoot = new juce::DynamicObject();
            rotRoot->setProperty ("rotation", juce::var (rotFilesArr));
            rotRoot->setProperty ("slugs", juce::var (rotSlugsArr));
            rotRoot->setProperty ("likedGenres", juce::var (likedGenresObj));
            const auto rotFile = base.getChildFile (".rotation.json");
            const auto rotText = juce::JSON::toString (juce::var (rotRoot), false);
            if (rotFile.loadFileAsString() != rotText)
            {
                rotFile.replaceWithText (rotText);
                changedFlag = true;
            }
        };

        std::vector<juce::String> orderedSlugs;
        std::set<juce::String> queuedSlugs;
        auto enqueueSlug = [&] (const juce::String& sl) {
            if (sl.isNotEmpty() && queuedSlugs.insert (sl).second)
                orderedSlugs.push_back (sl);
        };
        for (const auto& s : recentSlugs)
            enqueueSlug (s);
        for (const auto& le : likedEntries)
            enqueueSlug (le.slug);
        for (const auto& [slug, _] : purchased)
            enqueueSlug (slug);
        for (const auto& slug : allSlugs)
            enqueueSlug (slug);

        bool changed = false;
        int earlyRotationReady = 0;
        bool earlyNotified = false;
        for (const auto& slug : orderedSlugs)
        {
            if (const auto* td = ensureTrack (slug))
            {
                if (placeTrackInto (*td, tracksDir))
                {
                    const auto fn = trackPlacedName (*td);
                    validTrackNames.insert (fn);
                    validAllNames.insert (fn);
                    placeTrackInto (*td, allDir);
                    if (td->bought)
                        placeTrackInto (*td, purchasedDir);
                    changed = true;
                    if ((! td->isPrivate || td->bought) && downloadedAudio.count (slug) > 0)
                    {
                        ++earlyRotationReady;
                        if (! earlyNotified && earlyRotationReady >= 3)
                        {
                            flushLicensesJson (false, changed);
                            flushRotationJson (changed);
                            notifyWaiters (false);
                            earlyNotified = true;
                        }
                    }
                }
            }
        }

        // 2b. Purchased kits/packs with embedded playlist_tracks -> Purchased/<Kit Title>/ + All/
        for (const auto& [slug, pinfo] : purchased)
        {
            if (pinfo.playlistTracks.empty())
                continue;
            const auto kitName = juce::File::createLegalFileName (pinfo.title.isNotEmpty() ? pinfo.title : slug);
            const auto kitFolder = purchasedDir.getChildFile (kitName);
            for (const auto& et : pinfo.playlistTracks)
            {
                TrackData td;
                td.slug = et.slug.isNotEmpty() ? et.slug : (slug + "_" + et.title);
                td.title = et.title.isNotEmpty() ? et.title : "Track";
                td.displayName = et.artist;
                td.audioUrl = et.audioUrl;
                td.coverUrl = pinfo.coverUrl;
                td.bought = true;
                if (placeTrackInto (td, kitFolder))
                {
                    validAllNames.insert (trackPlacedName (td));
                    placeTrackInto (td, allDir);
                    changed = true;
                }
            }
        }

        // 3. User's playlists / albums / EPs / collections and populate matching subfolders
        if (auto* plDocs = syncRes["playlists"].getArray())
        {
            for (const auto& f : *plDocs)
            {
                const auto plTitle = fieldStr (f, "title").isNotEmpty()
                                         ? fieldStr (f, "title")
                                         : fieldStr (f, "name");
                if (plTitle.isEmpty()) continue;
                auto plType = fieldStr (f, "playlist_type");
                if (plType.isEmpty()) plType = fieldStr (f, "release_type");
                if (plType.isEmpty()) plType = fieldStr (f, "type");
                if (plType.isEmpty()) plType = fieldStr (f, "kind");
                if (plType.isEmpty()) plType = fieldStr (f, "category");
                plType = plType.toLowerCase().trim();
                const auto lowerTitle = plTitle.toLowerCase();
                const bool plFree = fieldBool (f, "allow_downloads") || fieldBool (f, "free_download");
                const auto packsDir = rootFolder().getChildFile ("Packs");
                const auto kitsDir = rootFolder().getChildFile ("Kits");
                juce::File catDir = playlistsDir;
                if (plType.contains ("album"))
                    catDir = albumsDir;
                else if (plType == "ep" || plType == "extended_play" || plType == "extended play")
                    catDir = epsDir;
                else if (plType.contains ("collection"))
                    catDir = collectionsDir;
                else if (plType.contains ("kit") || fieldBool (f, "is_kit") || fieldBool (f, "is_loop_kit"))
                    catDir = kitsDir;
                else if (plType.contains ("pack") || fieldBool (f, "is_pack") || fieldBool (f, "is_sample_pack"))
                    catDir = packsDir;
                else if (plType.isEmpty() || plType == "playlist")
                {
                    if (lowerTitle.contains ("loop kit") || lowerTitle.contains ("drum kit") || lowerTitle.contains ("sound kit")
                        || lowerTitle.contains ("midi kit") || lowerTitle.contains ("oneshot kit") || lowerTitle.contains ("one-shot kit"))
                        catDir = kitsDir;
                    else if (lowerTitle.contains ("sample pack") || lowerTitle.contains ("sound pack")
                             || lowerTitle.contains ("loop pack") || lowerTitle.contains ("preset pack"))
                        catDir = packsDir;
                }

                const auto safeName = juce::File::createLegalFileName (plTitle);
                const auto plFolder = catDir.getChildFile (safeName);
                // If this item used to land in Playlists/ before categorization, clean up the stale duplicate folder
                if (catDir != playlistsDir)
                {
                    const auto staleInPlaylists = playlistsDir.getChildFile (safeName);
                    if (staleInPlaylists.isDirectory())
                    {
                        staleInPlaylists.deleteRecursively();
                        changed = true;
                    }
                }
                auto slugsArr = f["track_slugs"];
                if (! slugsArr.isArray())
                    slugsArr = f["tracks"];
                std::set<juce::String> validPlNames;
                if (auto* arr = slugsArr.getArray())
                {
                    for (const auto& sv : *arr)
                    {
                        const auto slug = sv.isString() ? sv.toString() : fieldStr (sv, "slug");
                        if (slug.isEmpty()) continue;
                        if (const auto* td = ensureTrack (slug))
                        {
                            TrackData copy = *td;
                            if (plFree) copy.freeDownload = true;
                            if (copy.coverUrl.isEmpty())
                            {
                                copy.coverUrl = fieldStr (f, "cover_url");
                                if (copy.coverUrl.isEmpty()) copy.coverUrl = fieldStr (f, "cover");
                            }
                            if (copy.paletteStart.isEmpty()) copy.paletteStart = fieldStr (f, "palette_start").trim();
                            if (copy.paletteEnd.isEmpty()) copy.paletteEnd = fieldStr (f, "palette_end").trim();
                            if (placeTrackInto (copy, plFolder))
                            {
                                const auto fn = trackPlacedName (copy);
                                validPlNames.insert (fn);
                                validAllNames.insert (fn);
                                placeTrackInto (copy, allDir);
                                changed = true;
                            }
                        }
                    }
                }
                if (plFolder.isDirectory())
                {
                    for (const auto& e : juce::RangedDirectoryIterator (plFolder, false, "*", juce::File::findFiles))
                    {
                        const auto lf = e.getFile();
                        const auto ln = lf.getFileName().toLowerCase();
                        if (! ln.startsWithChar ('.') && ! ln.contains ("[stems]") && validPlNames.count (ln) == 0)
                        {
                            lf.deleteFile();
                            changed = true;
                        }
                    }
                }
            }
        }

        // Prune deleted / now-private / unliked cached files from Tracks/ and All/ once Firestore confirmed live state
        if (likesQueryOk)
        {
            auto pruneDir = [&] (const juce::File& dir, const std::set<juce::String>& validSet) {
                if (! dir.isDirectory()) return;
                for (const auto& e : juce::RangedDirectoryIterator (dir, false, "*", juce::File::findFiles))
                {
                    const auto lf = e.getFile();
                    const auto ln = lf.getFileName().toLowerCase();
                    if (ln.startsWithChar ('.') || ln.contains ("[stems]"))
                        continue;
                    if (validSet.count (ln) == 0)
                    {
                        lf.deleteFile();
                        changed = true;
                    }
                }
            };
            pruneDir (tracksDir, validTrackNames);
            pruneDir (allDir, validAllNames);
        }

        // 4. Write final .licenses.json & .rotation.json matching vibez.audio Home
        flushLicensesJson (true, changed);
        flushRotationJson (changed);

        if (changed || ! earlyNotified)
            notifyWaiters (true);
    }).detach();
}


struct GenreSpec
{
    const char* name;
    juce::uint32 colour;
    juce::juce_wchar iconCode;
};

inline const std::vector<GenreSpec>& genreSpecs()
{
    static const std::vector<GenreSpec> list = {
        { "Hip-Hop",      0xff9c3452, 0xe029 }, // mic
        { "Experimental", 0xff7d416f, 0xea4b }, // science
        { "Alternative",  0xff55613b, 0xf184 }, // alt_route
        { "Edm",          0xff1d5bb6, 0xea0b }, // bolt
        { "Trending",     0xffbb4a20, 0xef55 }, // local_fire_department
        { "Chill",        0xff2e7e68, 0xe541 }, // local_cafe
        { "Ambient",      0xff325e7b, 0xea46 }, // nights_stay
        { "Cloud Rap",    0xff635da4, 0xe2bd }, // cloud
        { "Hyperpop",     0xffa82db0, 0xe65f }, // auto_awesome
        { "Indie",        0xff42745a, 0xe019 }, // album
        { "Lo-Fi",        0xff4c6680, 0xf01f }, // headphones
        { "Remix",        0xff2c7681, 0xe040 }, // repeat
        { "Synthwave",    0xff6e3cc0, 0xe1c6 }, // wb_twilight
        { "R&B",          0xffa13c80, 0xe87d }, // favorite
        { "Soul",         0xffa46b21, 0xe430 }, // wb_sunny
    };
    return list;
}

inline juce::File genresRootFolder()
{
    auto dir = rootFolder().getChildFile ("Genres");
    dir.createDirectory();
    for (const auto& g : genreSpecs())
        dir.getChildFile (g.name).createDirectory();
    return dir;
}

struct PublicTrackSummary
{
    juce::String slug, docId, title, artist, artistHandle, authUserId, genre, bpm, musicalKey, audioUrl, coverUrl, paletteStart, paletteEnd;
    juce::StringArray tags;
    int score = 0;
    bool freeDownload = false;
    bool monetizeStreams = false;
};

inline PublicTrackSummary parseTrackFields (const juce::var& f, const juce::String& docName = {})
{
    PublicTrackSummary pt;
    pt.slug = fieldStr (f, "slug");
    if (pt.slug.isEmpty()) pt.slug = fieldStr (f, "id");
    if (pt.slug.isEmpty() && docName.isNotEmpty())
        pt.slug = docName.fromLastOccurrenceOf ("/", false, false);
    if (docName.isNotEmpty())
        pt.docId = docName.fromLastOccurrenceOf ("/", false, false).trim();
    if (pt.docId.isEmpty())
        pt.docId = fieldStr (f, "id").trim();
    if (pt.docId.isEmpty())
        pt.docId = pt.slug;
    pt.title = fieldStr (f, "title");
    if (pt.title.isEmpty()) pt.title = pt.slug;
    pt.authUserId = fieldStr (f, "auth_user_id").trim();
    {
        auto h = fieldStr (f, "artist_handle").trim();
        if (h.isEmpty()) h = fieldStr (f, "handle").trim();
        if (h.isEmpty()) h = fieldStr (f, "username").trim();
        pt.artistHandle = h.startsWithChar ('@') ? h.substring (1).trim() : h;
    }
    pt.artist = fieldStr (f, "artist_name").trim();
    if (pt.artist.isEmpty()) pt.artist = pt.artistHandle;
    pt.genre = fieldStr (f, "genre").trim();
    if (pt.genre.isEmpty()) pt.genre = fieldStr (f, "music_genre").trim();
    pt.bpm = fieldStr (f, "bpm").trim();
    pt.musicalKey = fieldStr (f, "musical_key").trim();
    if (pt.musicalKey.isEmpty()) pt.musicalKey = fieldStr (f, "key").trim();
    pt.audioUrl = fieldStr (f, "preview_url");
    if (pt.audioUrl.isEmpty()) pt.audioUrl = fieldStr (f, "audio_url");
    if (pt.audioUrl.isEmpty()) pt.audioUrl = fieldStr (f, "mp3_url");
    pt.coverUrl = fieldStr (f, "cover_url");
    if (pt.coverUrl.isEmpty()) pt.coverUrl = fieldStr (f, "cover_art_url");
    if (pt.coverUrl.isEmpty()) pt.coverUrl = fieldStr (f, "cover");
    pt.paletteStart = fieldStr (f, "palette_start").trim();
    pt.paletteEnd = fieldStr (f, "palette_end").trim();
    pt.freeDownload = fieldBool (f, "free_download") || fieldBool (f, "allow_downloads");
    pt.monetizeStreams = fieldBool (f, "monetize_streams");
    const int plays = fieldStr (f, "plays").getIntValue()
                    + fieldStr (f, "play_count").getIntValue()
                    + fieldStr (f, "plays_count").getIntValue();
    const int likes = fieldStr (f, "likes").getIntValue() + fieldStr (f, "likes_count").getIntValue();
    pt.score = plays + likes * 4;
    if (auto* ta = f["tags"].getArray())
    {
        for (const auto& tv : *ta)
            if (auto sVal = tv.toString().trim(); sVal.isNotEmpty())
                pt.tags.add (sVal.toLowerCase());
    }
    else if (f["tags"].isObject() && f["tags"]["arrayValue"].isObject())
    {
        if (auto* va = f["tags"]["arrayValue"]["values"].getArray())
            for (const auto& item : *va)
                if (auto sVal = item["stringValue"].toString().trim(); sVal.isNotEmpty())
                    pt.tags.add (sVal.toLowerCase());
    }
    return pt;
}

inline juce::Result fetchPublicTracks (vibezapi::Session& s, std::vector<PublicTrackSummary>& out,
                                       std::map<juce::String, bool>* liveVisibilityBySlug = nullptr)
{
    bool gotApiJson = false;
    if (s.secret.isNotEmpty())
    {
        juce::var parsed;
        if (vibezapi::getApi (vibezapi::apiUrl ("/api/mixx/catalog/tracks"), vibezapi::bearerToken (s), parsed).wasOk()
            && (parsed.isArray() || (parsed.isObject() && parsed["tracks"].isArray())))
        {
            gotApiJson = true;
            auto* arr = parsed.isArray() ? parsed.getArray() : parsed["tracks"].getArray();
            if (arr != nullptr)
            {
                for (const auto& f : *arr)
                {
                    if (! f.isObject())
                        continue;
                    auto pt = parseTrackFields (f);
                    const bool pub = isPublicTrackFields (f);
                    if (liveVisibilityBySlug != nullptr && pt.slug.isNotEmpty())
                        (*liveVisibilityBySlug)[pt.slug.toLowerCase()] = pub;
                    if (pub && pt.audioUrl.isNotEmpty())
                        out.push_back (std::move (pt));
                }
            }
        }
    }

    if (! gotApiJson)
    {
        juce::String pageToken;
        bool anyPage = false;
        for (int page = 0; page < 10; ++page)
        {
            juce::String url = "https://firestore.googleapis.com/v1/projects/vibez-73/databases/(default)/documents/tracks?pageSize=200";
            if (pageToken.isNotEmpty())
                url += "&pageToken=" + juce::URL::addEscapeChars (pageToken, false);
            juce::var parsed;
            const auto r = vibezapi::getApi (url, {}, parsed);
            if (r.failed() || ! parsed.isObject())
            {
                if (! anyPage)
                    return r.failed() ? r : juce::Result::fail ("Invalid tracks response");
                break;
            }
            anyPage = true;
            if (auto* docs = parsed["documents"].getArray())
            {
                for (const auto& doc : *docs)
                {
                    const auto& f = doc["fields"];
                    if (! f.isObject())
                        continue;
                    auto pt = parseTrackFields (f, doc["name"].toString());
                    const bool pub = isPublicTrackFields (f);
                    if (liveVisibilityBySlug != nullptr && pt.slug.isNotEmpty())
                        (*liveVisibilityBySlug)[pt.slug.toLowerCase()] = pub;
                    if (pub && pt.audioUrl.isNotEmpty())
                        out.push_back (std::move (pt));
                }
            }
            pageToken = parsed["nextPageToken"].toString().trim();
            if (pageToken.isEmpty())
                break;
        }
    }
    return juce::Result::ok();
}

inline std::mutex& genreSyncMutex()
{
    static std::mutex m;
    return m;
}

inline std::vector<PublicTrackSummary>& genreCatalogCache()
{
    static std::vector<PublicTrackSummary> c;
    return c;
}

inline std::set<juce::String>& activeGenreSyncs()
{
    static std::set<juce::String> s;
    return s;
}

inline bool isGenreSyncing (const juce::String& genreName)
{
    std::lock_guard<std::mutex> lk (genreSyncMutex());
    return activeGenreSyncs().count (genreName) > 0;
}

inline void warmGenreCatalogAsync (std::function<void()> onDone = {})
{
    static std::atomic<bool> started { false };
    if (started.exchange (true))
        return;
    auto sess = vibezapi::loadSession();
    std::thread ([sess = std::move (sess), onDone = std::move (onDone)] () mutable {
        std::vector<PublicTrackSummary> fetched;
        std::map<juce::String, bool> liveVisBySlug;
        if (fetchPublicTracks (sess, fetched, &liveVisBySlug).wasOk() && ! fetched.empty())
        {
            {
                std::lock_guard<std::mutex> lk (genreSyncMutex());
                if (genreCatalogCache().empty())
                    genreCatalogCache() = fetched;
            }

            std::set<juce::String> allLiveFilenames;
            std::map<juce::String, const PublicTrackSummary*> liveBySlug;
            for (const auto& t : fetched)
            {
                const auto displayBase = formatTrackFileBase (t.artist, t.title, t.bpm, t.musicalKey);
                const auto safeBase = juce::File::createLegalFileName (displayBase);
                const auto ext = extensionForUrl (t.audioUrl, ".mp3");
                allLiveFilenames.insert ((safeBase + ext).toLowerCase());
                if (t.slug.isNotEmpty())
                    liveBySlug[t.slug.toLowerCase()] = &t;
            }

            bool changed = false;
            const auto gRoot = genresRootFolder();
            if (gRoot.isDirectory())
            {
                for (const auto& gd : juce::RangedDirectoryIterator (gRoot, false, "*", juce::File::findDirectories))
                {
                    for (const auto& f : juce::RangedDirectoryIterator (gd.getFile(), false, "*", juce::File::findFiles))
                    {
                        const auto lf = f.getFile();
                        const auto ln = lf.getFileName().toLowerCase();
                        if (! ln.startsWithChar ('.') && allLiveFilenames.count (ln) == 0)
                        {
                            lf.deleteFile();
                            changed = true;
                        }
                    }
                }
            }

            const auto base = rootFolder();
            const auto licFile = base.getChildFile (".licenses.json");
            auto licVar = juce::JSON::parse (licFile);
            if (auto* licObj = licVar.getDynamicObject())
            {
                const auto& props = licObj->getProperties();
                std::vector<juce::Identifier> toRemove;
                for (int i = 0; i < props.size(); ++i)
                {
                    const auto keyId = props.getName (i);
                    const auto val = props.getValueAt (i);
                    if (! val.isObject())
                        continue;
                    const auto typeStr = val["type"].toString().toLowerCase();
                    if (typeStr == "purchased")
                        continue;
                    const auto slugLower = val["slug"].toString().trim().toLowerCase();
                    if (slugLower.isEmpty())
                        continue;
                    const auto visIt = liveVisBySlug.find (slugLower);
                    if (visIt != liveVisBySlug.end() && ! visIt->second)
                    {
                        toRemove.push_back (keyId);
                        const auto fn = keyId.toString();
                        for (const char* sub : { "All", "Tracks" })
                            base.getChildFile (sub).getChildFile (fn).deleteFile();
                        changed = true;
                        continue;
                    }
                    const auto liveIt = liveBySlug.find (slugLower);
                    if (liveIt != liveBySlug.end())
                    {
                        const auto* pt = liveIt->second;
                        if (auto* entryObj = val.getDynamicObject())
                        {
                            auto updateProp = [&] (const char* propName, const juce::String& nextVal) {
                                if (nextVal.isNotEmpty() && entryObj->getProperty (propName).toString() != nextVal)
                                {
                                    entryObj->setProperty (propName, nextVal);
                                    changed = true;
                                }
                            };
                            updateProp ("coverUrl", pt->coverUrl);
                            updateProp ("trackTitle", pt->title);
                            updateProp ("trackArtist", pt->artist);
                            updateProp ("paletteStart", pt->paletteStart);
                            updateProp ("paletteEnd", pt->paletteEnd);
                            updateProp ("genre", pt->genre);
                            updateProp ("docId", pt->docId);
                            updateProp ("authUserId", pt->authUserId);
                            if (! entryObj->hasProperty ("monetizeStreams")
                                || (bool) entryObj->getProperty ("monetizeStreams") != pt->monetizeStreams)
                            {
                                entryObj->setProperty ("monetizeStreams", pt->monetizeStreams);
                                changed = true;
                            }
                            updateProp ("url", buildTrackUrl (pt->artistHandle, pt->slug));
                        }
                    }
                }
                for (const auto& k : toRemove)
                    licObj->removeProperty (k);
                if (changed)
                    licFile.replaceWithText (juce::JSON::toString (licVar, false));
            }
            if (changed && onDone)
                juce::MessageManager::callAsync (std::move (onDone));
        }
    }).detach();
}

inline void syncGenreAsync (const juce::String& genreName, std::function<void()> onDone, bool forceRefresh = false)
{
    {
        std::lock_guard<std::mutex> lk (genreSyncMutex());
        if (activeGenreSyncs().count (genreName) > 0)
            return;
        activeGenreSyncs().insert (genreName);
    }

    auto sess = vibezapi::loadSession();
    std::thread ([genreName, onDone = std::move (onDone), sess = std::move (sess), forceRefresh] () mutable {
        std::vector<PublicTrackSummary> pool;
        {
            std::lock_guard<std::mutex> lk (genreSyncMutex());
            if (! forceRefresh && ! genreCatalogCache().empty())
                pool = genreCatalogCache();
        }
        if (pool.empty())
        {
            std::vector<PublicTrackSummary> fetched;
            if (fetchPublicTracks (sess, fetched).wasOk() && ! fetched.empty())
            {
                std::lock_guard<std::mutex> lk (genreSyncMutex());
                genreCatalogCache() = fetched;
                pool = std::move (fetched);
            }
        }

        const auto wantLower = genreName.toLowerCase().trim();
        const auto wantCompact = wantLower.removeCharacters (" -_");
        std::vector<PublicTrackSummary> matched;
        for (const auto& t : pool)
        {
            bool ok = (wantLower == "trending") || (t.genre.toLowerCase().trim() == wantLower);
            if (! ok && wantCompact.isNotEmpty())
            {
                if (t.genre.toLowerCase().removeCharacters (" -_").contains (wantCompact))
                    ok = true;
                for (const auto& tag : t.tags)
                    if (tag.removeCharacters (" -_").contains (wantCompact))
                        { ok = true; break; }
            }
            if (ok)
                matched.push_back (t);
        }
        juce::String ownHandle, ownLegacyUid;
        if (sess.signedIn)
        {
            const auto mf = fetchProfile (sess);
            if (mf.isObject())
            {
                ownHandle = fieldStr (mf, "handle").trim();
                if (ownHandle.isEmpty()) ownHandle = fieldStr (mf, "username").trim();
                ownLegacyUid = fieldStr (mf, "legacy_auth_user_id").trim();
            }
        }

        // Mix algorithm: blend free/own (~75%) and for-purchase (~25%) tracks, interleaved 3 free : 1 paid
        std::vector<PublicTrackSummary> freePool, paidPool;
        for (auto& t : matched)
        {
            if (t.freeDownload || isOwnTrackForSession (sess, ownHandle, ownLegacyUid, t.authUserId, t.artistHandle))
                freePool.push_back (std::move (t));
            else
                paidPool.push_back (std::move (t));
        }
        auto byScore = [] (const PublicTrackSummary& a, const PublicTrackSummary& b) { return a.score > b.score; };
        std::sort (freePool.begin(), freePool.end(), byScore);
        std::sort (paidPool.begin(), paidPool.end(), byScore);

        matched.clear();
        constexpr std::size_t maxGenreTracks = 16;
        std::size_t fi = 0, pi = 0;
        while (matched.size() < maxGenreTracks && (fi < freePool.size() || pi < paidPool.size()))
        {
            for (int k = 0; k < 3 && matched.size() < maxGenreTracks && fi < freePool.size(); ++k)
                matched.push_back (freePool[fi++]);
            if (matched.size() < maxGenreTracks && pi < paidPool.size())
                matched.push_back (paidPool[pi++]);
            else if (fi >= freePool.size() && pi < paidPool.size())
                matched.push_back (paidPool[pi++]);
        }

        const auto base = rootFolder();
        const auto genreDir = genresRootFolder().getChildFile (genreName);
        genreDir.createDirectory();
        const auto licFile = base.getChildFile (".licenses.json");

        std::mutex licWriteMutex;
        auto writeTrackMeta = [&] (const PublicTrackSummary& t, const juce::String& fileName) {
            std::lock_guard<std::mutex> lk (licWriteMutex);
            auto licVar = juce::JSON::parse (licFile);
            auto* licObj = licVar.getDynamicObject();
            if (licObj == nullptr)
            {
                licObj = new juce::DynamicObject();
                licVar = juce::var (licObj);
            }
            const auto key = fileName.toLowerCase();
            const auto existingEntry = licObj->getProperty (juce::Identifier (key));
            const bool alreadyPurchased = existingEntry.isObject() && existingEntry["type"].toString() == "purchased";
            const bool isOwn = isOwnTrackForSession (sess, ownHandle, ownLegacyUid, t.authUserId, t.artistHandle);
            if (alreadyPurchased)
            {
                if (auto* peObj = existingEntry.getDynamicObject())
                {
                    bool metaChanged = false;
                    auto patch = [&] (const char* propName, const juce::String& val) {
                        if (val.isNotEmpty() && peObj->getProperty (propName).toString() != val)
                        {
                            peObj->setProperty (propName, val);
                            metaChanged = true;
                        }
                    };
                    patch ("coverUrl", t.coverUrl);
                    patch ("trackTitle", t.title);
                    patch ("trackArtist", t.artist);
                    patch ("paletteStart", t.paletteStart);
                    patch ("paletteEnd", t.paletteEnd);
                    patch ("docId", t.docId);
                    patch ("authUserId", t.authUserId);
                    if (! peObj->hasProperty ("monetizeStreams")
                        || (bool) peObj->getProperty ("monetizeStreams") != t.monetizeStreams)
                    {
                        peObj->setProperty ("monetizeStreams", t.monetizeStreams);
                        metaChanged = true;
                    }
                    if (metaChanged)
                        licFile.replaceWithText (juce::JSON::toString (licVar, false));
                }
            }
            if (! alreadyPurchased)
            {
                auto* info = new juce::DynamicObject();
                if (isOwn)
                {
                    info->setProperty ("type", "own");
                    info->setProperty ("title", "Your Track");
                    info->setProperty ("terms", "Uploaded by you - Full rights & commercial use.");
                }
                else if (t.freeDownload)
                {
                    info->setProperty ("type", "free");
                    info->setProperty ("title", "Free Download");
                    const auto credit = t.artist.isNotEmpty() ? ("Credit " + t.artist + ".") : juce::String ("Credit producer.");
                    info->setProperty ("terms", "Non-profit / demo use only. " + credit + " Purchase a license on vibez for commercial release.");
                }
                else
                {
                    const auto artistLabel = t.artist.isNotEmpty() ? t.artist : juce::String ("the producer");
                    info->setProperty ("type", "locked");
                    info->setProperty ("title", "Purchase Required");
                    info->setProperty ("terms", "Preview only. Click lock icon to purchase a license from " + artistLabel + " on vibez.");
                }
                if (t.title.isNotEmpty())
                    info->setProperty ("trackTitle", t.title);
                if (t.artist.isNotEmpty())
                    info->setProperty ("trackArtist", t.artist);
                if (t.coverUrl.isNotEmpty())
                    info->setProperty ("coverUrl", t.coverUrl);
                if (t.paletteStart.isNotEmpty())
                    info->setProperty ("paletteStart", t.paletteStart);
                if (t.paletteEnd.isNotEmpty())
                    info->setProperty ("paletteEnd", t.paletteEnd);
                if (t.genre.isNotEmpty())
                    info->setProperty ("genre", t.genre);
                {
                    juce::Array<juce::var> tagArr;
                    std::set<juce::String> seenTags;
                    auto addTag = [&] (juce::String tg) {
                        tg = tg.trim().toLowerCase().trimCharactersAtStart ("#").trim();
                        if (tg.isEmpty() || tg == "vibez" || tg == "mixx") return;
                        tg = "#" + tg;
                        if (seenTags.insert (tg).second)
                            tagArr.add (tg);
                    };
                    if (t.genre.isNotEmpty())
                        addTag (t.genre);
                    for (const auto& tg : t.tags)
                        addTag (tg);
                    if (! tagArr.isEmpty())
                        info->setProperty ("tags", juce::var (tagArr));
                }
                if (t.slug.isNotEmpty())
                    info->setProperty ("slug", t.slug);
                const auto docId = t.docId.isNotEmpty() ? t.docId : t.slug;
                if (docId.isNotEmpty())
                    info->setProperty ("docId", docId);
                if (t.authUserId.isNotEmpty())
                    info->setProperty ("authUserId", t.authUserId);
                info->setProperty ("monetizeStreams", t.monetizeStreams);
                info->setProperty ("url", buildTrackUrl (t.artistHandle, t.slug));
                licObj->setProperty (juce::Identifier (key), juce::var (info));
                licFile.replaceWithText (juce::JSON::toString (licVar, false));
            }
        };

        // Download up to 4 tracks concurrently and notify the UI progressively as each track lands!
        std::atomic<std::size_t> nextIdx { 0 };
        std::atomic<juce::int64> lastNotifyMs { 0 };
        const int workerCount = (int) std::min<std::size_t> (4, matched.size());
        std::vector<std::thread> workers;
        workers.reserve ((std::size_t) workerCount);
        for (int w = 0; w < workerCount; ++w)
        {
            workers.emplace_back ([&] {
                for (;;)
                {
                    const auto idx = nextIdx.fetch_add (1);
                    if (idx >= matched.size())
                        break;
                    const auto& t = matched[idx];
                    const auto displayBase = formatTrackFileBase (t.artist, t.title, t.bpm, t.musicalKey);
                    const auto safeBase = juce::File::createLegalFileName (displayBase);
                    const auto ext = extensionForUrl (t.audioUrl, ".mp3");
                    const auto fileName = safeBase + ext;
                    const auto dest = genreDir.getChildFile (fileName);
                    if (! dest.existsAsFile())
                    {
                        const auto oldBase = juce::File::createLegalFileName (t.artist.isNotEmpty() ? (t.artist + " - " + t.title) : t.title);
                        if (oldBase.isNotEmpty() && oldBase != safeBase)
                        {
                            const auto oldFile = genreDir.getChildFile (oldBase + ext);
                            if (oldFile.existsAsFile() && oldFile.getSize() > 0)
                                oldFile.moveFileTo (dest);
                        }
                    }
                    const bool existed = dest.existsAsFile() && dest.getSize() > 0;
                    if (existed || downloadIfMissing (t.audioUrl, dest))
                    {
                        writeTrackMeta (t, fileName);
                        if (! existed && onDone)
                        {
                            const auto now = juce::Time::currentTimeMillis();
                            auto prev = lastNotifyMs.load();
                            if (now - prev >= 250 && lastNotifyMs.compare_exchange_strong (prev, now))
                                juce::MessageManager::callAsync (onDone);
                        }
                    }
                }
            });
        }
        for (auto& th : workers)
            if (th.joinable())
                th.join();

        // Prune deleted or now-private tracks from this genre folder when the catalog returned live data
        if (! pool.empty() && genreDir.isDirectory())
        {
            std::set<juce::String> liveGenreFiles;
            for (const auto& t : matched)
            {
                const auto displayBase = formatTrackFileBase (t.artist, t.title, t.bpm, t.musicalKey);
                const auto safeBase = juce::File::createLegalFileName (displayBase);
                const auto ext = extensionForUrl (t.audioUrl, ".mp3");
                liveGenreFiles.insert ((safeBase + ext).toLowerCase());
            }
            for (const auto& e : juce::RangedDirectoryIterator (genreDir, false, "*", juce::File::findFiles))
            {
                const auto lf = e.getFile();
                const auto ln = lf.getFileName().toLowerCase();
                if (! ln.startsWithChar ('.') && liveGenreFiles.count (ln) == 0)
                    lf.deleteFile();
            }
        }

        {
            std::lock_guard<std::mutex> lk (genreSyncMutex());
            activeGenreSyncs().erase (genreName);
        }
        if (onDone)
            juce::MessageManager::callAsync (std::move (onDone));
    }).detach();
}

} // namespace vibezlikes
} // namespace mixx
