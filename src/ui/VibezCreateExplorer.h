#pragma once

#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include "platform/Paths.h"
#include "ui/FileChoosers.h"
#include "ui/Icons.h"
#include "ui/Theme.h"
#include "ui/WindowOwner.h"

#include <algorithm>
#include <atomic>
#include <functional>
#include <mutex>
#include <thread>
#include <vector>
#if JUCE_MAC
#include <CoreGraphics/CGEventSource.h>
#endif

#ifndef MIXX_HAS_MODERN_WEBVIEW
 #if JUCE_WEB_BROWSER && (! JUCE_WINDOWS || JUCE_USE_WIN_WEBVIEW2 || JUCE_USE_WIN_WEBVIEW2_WITH_STATIC_LINKING)
  #define MIXX_HAS_MODERN_WEBVIEW 1
 #else
  #define MIXX_HAS_MODERN_WEBVIEW 0
 #endif
#endif

namespace mixx
{

namespace vibezapi
{
struct Session
{
    juce::String secret, username, tier, uid, email, idToken, refreshToken, provider;
    bool signedIn = false;
};

inline juce::String apiBaseUrl()
{
    auto env = juce::SystemStats::getEnvironmentVariable ("MIXX_API_BASE_URL", {}).trim();
    while (env.endsWithChar ('/'))
        env = env.dropLastCharacters (1);
    return env.isNotEmpty() ? env : juce::String ("https://vibez.audio");
}

inline juce::String apiUrl (const juce::String& path)
{
    return apiBaseUrl() + (path.startsWithChar ('/') ? path : ("/" + path));
}

inline juce::String bearerToken (const Session& s)
{
    return s.secret.isNotEmpty() ? s.secret : s.idToken;
}

inline juce::File sessionFile()
{
    auto root = juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory);
   #if JUCE_MAC
    root = root.getChildFile ("Application Support");
   #endif
    return root.getChildFile ("mixx/Account/session.json");
}

inline Session loadSession()
{
    Session s;
    const auto f = sessionFile();
    if (! f.existsAsFile())
        return s;
    const auto json = juce::JSON::parse (f);
    if (! json.isObject())
        return s;
    s.provider = json["provider"].toString();
    s.uid = json["uid"].toString();
    s.email = json["email"].toString();
    s.idToken = json["idToken"].toString();
    s.refreshToken = json["refreshToken"].toString();
    s.secret = json["secret"].toString();
    if ((s.provider == "vibez" || s.uid.isNotEmpty()) && bearerToken (s).isNotEmpty())
    {
        s.username = json["username"].toString();
        if (s.username.isEmpty())
            s.username = s.email.upToFirstOccurrenceOf ("@", false, false);
        s.tier = "vibez";
        s.signedIn = s.username.isNotEmpty() || s.uid.isNotEmpty();
        return s;
    }
    const auto lease = json["lease"].toString();
    if (s.secret.length() == 64 && lease.containsChar ('.'))
    {
        auto b64 = lease.upToFirstOccurrenceOf (".", false, false).replaceCharacter ('-', '+').replaceCharacter ('_', '/');
        while (b64.length() % 4 != 0) b64 += "=";
        juce::MemoryOutputStream out;
        if (juce::Base64::convertFromBase64 (out, b64))
        {
            const auto payload = juce::JSON::parse (juce::String::fromUTF8 ((const char*) out.getData(), (int) out.getDataSize()));
            if (payload.isObject())
            {
                s.username = payload["name"].toString();
                s.tier = payload["tier"].toString();
                s.signedIn = s.username.isNotEmpty();
            }
        }
    }
    return s;
}

inline juce::String jsonBody (const juce::var& v)
{
    return v.isVoid() ? juce::String ("{}") : juce::JSON::toString (v, true);
}

inline juce::String sanitizeStorageFileName (const juce::String& name, const juce::String& fallback)
{
    juce::String out;
    for (int i = 0; i < name.length(); ++i)
    {
        const auto ch = name[i];
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')
            || ch == '.' || ch == '_' || ch == '-')
            out << ch;
        else
            out << '_';
    }
    out = out.trimCharactersAtStart ("._").substring (0, 120);
    return out.isNotEmpty() ? out : fallback;
}

inline juce::String sanitizeTrackSlug (const juce::String& raw)
{
    juce::String out;
    bool prevDash = false;
    const auto lower = raw.toLowerCase();
    for (int i = 0; i < lower.length(); ++i)
    {
        const auto ch = lower[i];
        if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9'))
        {
            out << ch;
            prevDash = false;
        }
        else if (! prevDash && out.isNotEmpty())
        {
            out << '-';
            prevDash = true;
        }
    }
    out = out.trimCharactersAtEnd ("-").substring (0, 100);
    if (out.isEmpty())
        out = "track-" + juce::String (juce::Time::currentTimeMillis());
    return out;
}

struct CloudUploadMeta
{
    juce::String title, slug, description, tags, key, visibility = "Private";
    double bpm = 0.0;
    bool freeDownload = false;
    juce::File coverFile;
    double coverZoom = 1.0, coverOffsetX = 0.0, coverOffsetY = 0.0;
};

inline juce::Result getApi (const juce::String& url, const juce::String& token, juce::var& out)
{
    int code = 0;
    juce::String headers;
    if (token.isNotEmpty())
        headers = "Authorization: Bearer " + token + "\r\n";
    auto opts = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                    .withHttpRequestCmd ("GET")
                    .withNumRedirectsToFollow (2)
                    .withConnectionTimeoutMs (15000)
                    .withStatusCode (&code)
                    .withExtraHeaders (headers);
    auto stream = juce::URL::createWithoutParsing (url).createInputStream (opts);
    if (stream == nullptr)
        return juce::Result::fail ("Could not reach vibez.audio.");
    juce::MemoryBlock bytes;
    stream->readIntoMemoryBlock (bytes, 4 * 1024 * 1024);
    out = juce::JSON::parse (juce::String::fromUTF8 ((const char*) bytes.getData(), (int) bytes.getSize()));
    if (code < 200 || code >= 300)
        return juce::Result::fail (out["error"].toString().isNotEmpty() ? out["error"].toString() : ("HTTP " + juce::String (code)));
    return juce::Result::ok();
}

inline juce::Result postApi (const juce::String& url, const juce::String& secret, const juce::var& body, juce::var& out)
{
    int code = 0;
    juce::String headers = "Content-Type: application/json\r\n";
    if (secret.isNotEmpty())
        headers += "Authorization: Bearer " + secret + "\r\n";
    auto opts = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inPostData)
                    .withHttpRequestCmd ("POST")
                    .withNumRedirectsToFollow (0)
                    .withConnectionTimeoutMs (15000)
                    .withStatusCode (&code)
                    .withExtraHeaders (headers);
    auto stream = juce::URL (url).withPOSTData (jsonBody (body)).createInputStream (opts);
    if (stream == nullptr)
        return juce::Result::fail ("Could not reach vibez.audio.");
    juce::MemoryBlock bytes;
    stream->readIntoMemoryBlock (bytes, 2 * 1024 * 1024);
    out = juce::JSON::parse (juce::String::fromUTF8 ((const char*) bytes.getData(), (int) bytes.getSize()));
    if (code != 200 || ! out.isObject())
        return juce::Result::fail (out["error"].toString().isNotEmpty() ? out["error"].toString() : ("HTTP " + juce::String (code)));
    return juce::Result::ok();
}

inline juce::Result postApiAny (const juce::String& url, const juce::String& token, const juce::var& body, juce::var& out,
                                int* outStatusCode = nullptr)
{
    int code = 0;
    juce::String headers = "Content-Type: application/json\r\n";
    if (token.isNotEmpty())
        headers += "Authorization: Bearer " + token + "\r\n";
    auto opts = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inPostData)
                    .withHttpRequestCmd ("POST")
                    .withNumRedirectsToFollow (0)
                    .withConnectionTimeoutMs (20000)
                    .withStatusCode (&code)
                    .withExtraHeaders (headers);
    auto stream = juce::URL::createWithoutParsing (url).withPOSTData (jsonBody (body)).createInputStream (opts);
    if (outStatusCode != nullptr)
        *outStatusCode = code;
    if (stream == nullptr)
        return juce::Result::fail ("Could not reach service.");
    juce::MemoryBlock bytes;
    stream->readIntoMemoryBlock (bytes, 16 * 1024 * 1024);
    out = juce::JSON::parse (juce::String::fromUTF8 ((const char*) bytes.getData(), (int) bytes.getSize()));
    if (code < 200 || code >= 300 || (! out.isObject() && ! out.isArray()))
        return juce::Result::fail (out["error"].toString().isNotEmpty() ? out["error"].toString() : ("HTTP " + juce::String (code)));
    return juce::Result::ok();
}

inline bool isJwtExpiredOrSoon (const juce::String& jwt, juce::int64 leewaySec = 120)
{
    juce::StringArray parts;
    parts.addTokens (jwt.trim(), ".", "");
    if (parts.size() < 3)
        return true;
    auto b64 = parts[1].replaceCharacter ('-', '+').replaceCharacter ('_', '/');
    while (b64.length() % 4 != 0)
        b64 += "=";
    juce::MemoryOutputStream out;
    if (! juce::Base64::convertFromBase64 (out, b64))
        return true;
    const auto payload = juce::JSON::parse (juce::String::fromUTF8 ((const char*) out.getData(), (int) out.getDataSize()));
    if (! payload.isObject())
        return true;
    const auto exp = (juce::int64) payload["exp"];
    const auto nowSec = juce::Time::getCurrentTime().toMilliseconds() / 1000;
    return exp <= 0 || exp <= nowSec + leewaySec;
}

inline std::mutex& firebaseKeyMutex()
{
    static std::mutex mtx;
    return mtx;
}

inline juce::String& firebaseKeyCache()
{
    static juce::String cached;
    return cached;
}

inline juce::String fetchFirebaseWebApiKey()
{
    {
        std::lock_guard<std::mutex> lk (firebaseKeyMutex());
        if (firebaseKeyCache().isNotEmpty())
            return firebaseKeyCache();
    }

    int code = 0;
    auto opts = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                    .withHttpRequestCmd ("GET")
                    .withNumRedirectsToFollow (2)
                    .withConnectionTimeoutMs (12000)
                    .withStatusCode (&code);
    auto stream = juce::URL::createWithoutParsing (apiUrl ("/firebase-client.js?v=100")).createInputStream (opts);
    if (stream == nullptr || code < 200 || code >= 300)
        return {};
    juce::MemoryBlock bytes;
    stream->readIntoMemoryBlock (bytes, 1024 * 1024);
    const auto js = juce::String::fromUTF8 ((const char*) bytes.getData(), (int) bytes.getSize());

    const int pos = js.indexOf ("apiKey");
    if (pos < 0)
        return {};
    int idx = pos + 6;
    while (idx < js.length() && (js[idx] == ' ' || js[idx] == '\t' || js[idx] == '\r' || js[idx] == '\n'))
        ++idx;
    if (idx >= js.length() || js[idx] != ':')
        return {};
    ++idx;
    while (idx < js.length() && (js[idx] == ' ' || js[idx] == '\t' || js[idx] == '\r' || js[idx] == '\n'))
        ++idx;
    if (idx >= js.length())
        return {};
    const auto quote = js[idx];
    if (quote != '"' && quote != '\'')
        return {};
    ++idx;
    juce::String parsedKey;
    while (idx < js.length() && js[idx] != quote)
    {
        const auto ch = js[idx];
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_')
            parsedKey << ch;
        else
            return {};
        if (parsedKey.length() > 80)
            return {};
        ++idx;
    }
    if (idx >= js.length() || js[idx] != quote || parsedKey.length() < 20)
        return {};

    std::lock_guard<std::mutex> lk (firebaseKeyMutex());
    firebaseKeyCache() = parsedKey;
    return firebaseKeyCache();
}

inline juce::String cachedFirebaseWebApiKey()
{
    {
        std::lock_guard<std::mutex> lk (firebaseKeyMutex());
        if (firebaseKeyCache().isNotEmpty())
            return firebaseKeyCache();
    }
    static std::once_flag initOnce;
    std::call_once (initOnce, [] {
        std::thread ([] { fetchFirebaseWebApiKey(); }).detach();
    });
    return {};
}

inline juce::String buildWebAuthSyncScript (const Session& sess)
{
    if (! sess.signedIn || sess.uid.isEmpty()
        || (sess.refreshToken.isEmpty() && sess.idToken.isEmpty()))
        return {};

    auto* authObj = new juce::DynamicObject();
    authObj->setProperty ("uid", sess.uid);
    authObj->setProperty ("email", sess.email);
    authObj->setProperty ("username", sess.username);
    authObj->setProperty ("idToken", sess.idToken);
    authObj->setProperty ("refreshToken", sess.refreshToken);
    authObj->setProperty ("apiKey", cachedFirebaseWebApiKey());
    const auto authJson = juce::JSON::toString (juce::var (authObj), false);

    return R"JS(
(function() {
  if (!/(^|\.)vibez\.audio$/i.test(window.location.hostname)) return;
  const mixxAuth = )JS" + authJson + R"JS(;
  if (!mixxAuth || !mixxAuth.uid || (!mixxAuth.refreshToken && !mixxAuth.idToken)) return;

  function decodeJwtExpMs(tok) {
    try {
      const parts = String(tok || '').split('.');
      if (parts.length < 2) return Date.now() + 3000 * 1000;
      let b64 = parts[1].replace(/-/g, '+').replace(/_/g, '/');
      while (b64.length % 4 !== 0) b64 += '=';
      const claims = JSON.parse(atob(b64));
      if (claims && typeof claims.exp === 'number' && claims.exp > 0)
        return claims.exp * 1000;
    } catch (_) {}
    return Date.now() + 3000 * 1000;
  }

  function makeUserObj(apiKey) {
    const nowStr = String(Date.now());
    const disp = String(mixxAuth.username || (mixxAuth.email ? mixxAuth.email.split('@')[0] : '') || 'vibez');
    const em = String(mixxAuth.email || '');
    return {
      uid: String(mixxAuth.uid),
      email: em,
      emailVerified: true,
      displayName: disp,
      isAnonymous: false,
      providerData: [{
        providerId: 'password',
        uid: em || String(mixxAuth.uid),
        displayName: disp,
        email: em || null,
        phoneNumber: null,
        photoURL: null
      }],
      stsTokenManager: {
        refreshToken: String(mixxAuth.refreshToken || ''),
        accessToken: String(mixxAuth.idToken || ''),
        expirationTime: decodeJwtExpMs(mixxAuth.idToken)
      },
      createdAt: nowStr,
      lastLoginAt: nowStr,
      apiKey: String(apiKey),
      appName: '[DEFAULT]'
    };
  }

  function seedAuthStorage(apiKey) {
    if (!apiKey) return Promise.resolve();
    const fKey = 'firebase:authUser:' + apiKey + ':[DEFAULT]';
    const userObj = makeUserObj(apiKey);
    try {
      localStorage.setItem('__mixx_fb_apikey', apiKey);
      localStorage.setItem('vibez:auth_epoch', '2026-11-15-v1');
      const raw = localStorage.getItem(fKey);
      let existingUid = '';
      try { existingUid = raw ? (JSON.parse(raw).uid || '') : ''; } catch (_) {}
      if (existingUid !== mixxAuth.uid)
        localStorage.setItem(fKey, JSON.stringify(userObj));
    } catch (_) {}

    return new Promise((resolve) => {
      try {
        const req = indexedDB.open('firebaseLocalStorageDb', 1);
        req.onupgradeneeded = (ev) => {
          try {
            const idb = ev.target.result;
            if (!idb.objectStoreNames.contains('firebaseLocalStorage'))
              idb.createObjectStore('firebaseLocalStorage', { keyPath: 'fbase_key' });
          } catch (_) {}
        };
        req.onsuccess = (ev) => {
          try {
            const idb = ev.target.result;
            if (!idb.objectStoreNames.contains('firebaseLocalStorage')) { resolve(); return; }
            const tx = idb.transaction('firebaseLocalStorage', 'readwrite');
            const store = tx.objectStore('firebaseLocalStorage');
            const gReq = store.get(fKey);
            gReq.onsuccess = () => {
              try {
                const res = gReq.result;
                if (!res || !res.value || res.value.uid !== mixxAuth.uid)
                  store.put({ fbase_key: fKey, value: userObj });
              } catch (_) {}
            };
            tx.oncomplete = () => resolve();
            tx.onerror = () => resolve();
            tx.onabort = () => resolve();
          } catch (_) { resolve(); }
        };
        req.onerror = () => resolve();
      } catch (_) { resolve(); }
    });
  }

  try { localStorage.setItem('vibez:auth_epoch', '2026-11-15-v1'); } catch (_) {}
  let initialKey = mixxAuth.apiKey || '';
  if (!initialKey) {
    try { initialKey = localStorage.getItem('__mixx_fb_apikey') || ''; } catch (_) {}
  }
  if (initialKey) {
    try {
      const fKey = 'firebase:authUser:' + initialKey + ':[DEFAULT]';
      const curRaw = localStorage.getItem(fKey);
      let curUid = '';
      try { curUid = curRaw ? (JSON.parse(curRaw).uid || '') : ''; } catch (_) {}
      if (curUid !== mixxAuth.uid)
        localStorage.setItem(fKey, JSON.stringify(makeUserObj(initialKey)));
    } catch (_) {}
    seedAuthStorage(initialKey);
  }

  function startAuthHydrationWatch() {
    let ticks = 0;
    const authTimer = setInterval(() => {
      ticks++;
      const fb = window.vibezFirebase;
      const cfgKey = (fb && fb.config && fb.config.apiKey) ? String(fb.config.apiKey) : '';
      const activeKey = cfgKey || initialKey;
      if (cfgKey) {
        try { localStorage.setItem('__mixx_fb_apikey', cfgKey); } catch (_) {}
      }
      const u = (fb && typeof fb.getCurrentUser === 'function') ? fb.getCurrentUser() : null;
      if (u && u.uid === mixxAuth.uid) {
        try { sessionStorage.removeItem('__mixx_auth_sync_reloaded'); } catch (_) {}
        clearInterval(authTimer);
        return;
      }
      if (ticks >= 6 && activeKey) {
        let reloadedUid = '';
        try { reloadedUid = sessionStorage.getItem('__mixx_auth_sync_reloaded') || ''; } catch (_) {}
        if (reloadedUid !== mixxAuth.uid) {
          clearInterval(authTimer);
          try { sessionStorage.setItem('__mixx_auth_sync_reloaded', mixxAuth.uid); } catch (_) {}
          seedAuthStorage(activeKey).then(() => { window.location.reload(); });
          return;
        }
      }
      if (ticks >= 40)
        clearInterval(authTimer);
    }, 150);
  }

  if (document.readyState === 'loading')
    document.addEventListener('DOMContentLoaded', startAuthHydrationWatch, { once: true });
  else
    startAuthHydrationWatch();
})();
)JS";
}

inline bool ensureFreshIdToken (Session& s, bool forceRefresh = false)
{
    if (! s.signedIn || s.secret.isNotEmpty())
        return s.signedIn;
    if (! forceRefresh && s.idToken.isNotEmpty() && ! isJwtExpiredOrSoon (s.idToken))
        return true;
    if (s.refreshToken.isEmpty())
        return s.idToken.isNotEmpty() && ! isJwtExpiredOrSoon (s.idToken, 0);

    static std::mutex refreshMtx;
    std::lock_guard<std::mutex> lk (refreshMtx);

    // Check if another thread already refreshed and persisted a newer token for this user.
    if (! forceRefresh)
    {
        const auto diskSess = loadSession();
        if (diskSess.signedIn && diskSess.uid == s.uid && diskSess.idToken.isNotEmpty() && ! isJwtExpiredOrSoon (diskSess.idToken))
        {
            s.idToken = diskSess.idToken;
            if (diskSess.refreshToken.isNotEmpty())
                s.refreshToken = diskSess.refreshToken;
            return true;
        }
    }

    const auto apiKey = fetchFirebaseWebApiKey();
    if (apiKey.isEmpty())
        return false;

    const auto tokenUrl = "https://securetoken.googleapis.com/v1/token?key=" + juce::URL::addEscapeChars (apiKey, true);
    const auto postBody = "grant_type=refresh_token&refresh_token=" + juce::URL::addEscapeChars (s.refreshToken, true);
    int code = 0;
    auto opts = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inPostData)
                    .withHttpRequestCmd ("POST")
                    .withNumRedirectsToFollow (0)
                    .withConnectionTimeoutMs (15000)
                    .withStatusCode (&code)
                    .withExtraHeaders ("Content-Type: application/x-www-form-urlencoded\r\n");
    auto stream = juce::URL::createWithoutParsing (tokenUrl).withPOSTData (postBody).createInputStream (opts);
    if (stream == nullptr || code < 200 || code >= 300)
        return false;

    juce::MemoryBlock bytes;
    stream->readIntoMemoryBlock (bytes, 512 * 1024);
    const auto res = juce::JSON::parse (juce::String::fromUTF8 ((const char*) bytes.getData(), (int) bytes.getSize()));
    if (! res.isObject())
        return false;

    const auto newIdToken = res["id_token"].toString().trim();
    if (newIdToken.isEmpty())
        return false;
    s.idToken = newIdToken;
    const auto newRefresh = res["refresh_token"].toString().trim();
    if (newRefresh.isNotEmpty())
        s.refreshToken = newRefresh;

    const auto sf = sessionFile();
    auto diskVar = juce::JSON::parse (sf);
    auto* diskObj = diskVar.getDynamicObject();
    if (diskObj == nullptr)
    {
        diskObj = new juce::DynamicObject();
        diskVar = juce::var (diskObj);
    }
    diskObj->setProperty ("idToken", s.idToken);
    if (s.refreshToken.isNotEmpty())
        diskObj->setProperty ("refreshToken", s.refreshToken);
    diskObj->setProperty ("seen", (double) juce::Time::getCurrentTime().toMilliseconds() / 1000.0);
    sf.getParentDirectory().createDirectory();
    sf.replaceWithText (juce::JSON::toString (diskVar, true));
    return true;
}

inline juce::Result uploadStemsToPublicApi (const Session& sess, const juce::File& file, const juce::String& slug,
                                            juce::String& outDownloadUrl)
{
    const auto token = bearerToken (sess);
    if (token.isEmpty())
        return juce::Result::fail ("Not signed in to vibez.audio.");
    if (! file.existsAsFile() || file.getSize() <= 0)
        return juce::Result::fail ("File is empty.");
    auto* req = new juce::DynamicObject();
    req->setProperty ("slug", slug);
    req->setProperty ("filename", sanitizeStorageFileName (file.getFileName(), "stems.zip"));
    req->setProperty ("bytes", file.getSize());
    juce::var ticket;
    if (auto r = postApi (apiUrl ("/api/mixx/stems/upload"), token, juce::var (req), ticket); r.failed())
        return r;
    const juce::String uploadUrl = ticket["uploadUrl"].toString();
    if (! uploadUrl.startsWith ("https://"))
        return juce::Result::fail ("Invalid stems upload URL from vibez.audio.");
    juce::MemoryBlock bytes;
    if (! file.loadFileAsData (bytes))
        return juce::Result::fail ("Could not read stems archive.");
    int code = 0;
    auto putOpts = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inPostData)
                       .withHttpRequestCmd ("PUT")
                       .withNumRedirectsToFollow (0)
                       .withConnectionTimeoutMs (120000)
                       .withStatusCode (&code)
                       .withExtraHeaders ("Content-Type: application/zip\r\n");
    auto putStream = juce::URL (uploadUrl).withPOSTData (bytes).createInputStream (putOpts);
    if (putStream == nullptr || code < 200 || code >= 300)
        return juce::Result::fail ("Stems upload failed (HTTP " + juce::String (code) + ").");
    outDownloadUrl = ticket["downloadUrl"].toString();
    return juce::Result::ok();
}

inline juce::Result uploadProjectToCloud (const juce::String& secret, const juce::File& zipFile, const juce::String& title, double bpm, juce::var& savedOut)
{
    if (! zipFile.existsAsFile() || zipFile.getSize() <= 0)
        return juce::Result::fail ("Project package is empty.");
    auto* req = new juce::DynamicObject();
    req->setProperty ("title", title);
    req->setProperty ("bpm", bpm);
    req->setProperty ("bytes", zipFile.getSize());
    juce::var ticket;
    auto r = postApi (apiUrl ("/api/mixx/projects/upload"), secret, juce::var (req), ticket);
    if (r.failed())
        return r;
    const juce::String uploadUrl = ticket["uploadUrl"].toString();
    if (! uploadUrl.startsWith ("https://"))
        return juce::Result::fail ("Invalid upload URL from vibez.audio.");
    juce::MemoryBlock bytes;
    if (! zipFile.loadFileAsData (bytes))
        return juce::Result::fail ("Could not read project zip.");
    int code = 0;
    auto putOpts = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inPostData)
                       .withHttpRequestCmd ("PUT")
                       .withNumRedirectsToFollow (0)
                       .withConnectionTimeoutMs (60000)
                       .withStatusCode (&code)
                       .withExtraHeaders ("Content-Type: application/zip\r\n");
    auto putStream = juce::URL (uploadUrl).withPOSTData (bytes).createInputStream (putOpts);
    if (putStream == nullptr || code < 200 || code >= 300)
        return juce::Result::fail ("Upload to vibez.audio storage failed (HTTP " + juce::String (code) + ").");
    auto* fin = new juce::DynamicObject();
    fin->setProperty ("uploadId", ticket["uploadId"]);
    return postApi (apiUrl ("/api/mixx/projects/finalize"), secret, juce::var (fin), savedOut);
}

inline juce::Result downloadCloudProject (const juce::String& secret, const juce::String& projectId, juce::File& outFile)
{
    auto* req = new juce::DynamicObject();
    req->setProperty ("projectId", projectId);
    juce::var resp;
    auto r = postApi (apiUrl ("/api/mixx/projects/download"), secret, juce::var (req), resp);
    if (r.failed()) return r;
    const juce::String signedUrl = resp["signedUrl"].toString();
    if (! signedUrl.startsWith ("https://"))
        return juce::Result::fail ("Invalid download URL.");
    const auto base = mixx::platform::projectsOnlineFolder();
    base.createDirectory();
    auto name = juce::File::createLegalFileName (resp["project"]["title"].toString()).substring (0, 80);
    if (name.isEmpty()) name = "vibez-project";
    outFile = base.getChildFile (name + ".zip");
    int code = 0;
    auto stream = juce::URL (signedUrl).createInputStream (
        juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress).withNumRedirectsToFollow (2).withConnectionTimeoutMs (60000).withStatusCode (&code));
    if (stream == nullptr || code != 200)
        return juce::Result::fail ("Download failed.");
    juce::FileOutputStream out (outFile);
    if (! out.openedOk()) return juce::Result::fail ("Could not write file.");
    out.writeFromInputStream (*stream, -1);
    out.flush();
    return out.getStatus();
}

inline juce::Result syncCloudProjectVersion (Session& sess, const juce::String& cloudSlug, const juce::String& title,
                                             double bpm, const juce::File& zipFile, bool isNewVersion, juce::String& outVersionId)
{
    const auto token = bearerToken (sess);
    if (token.isEmpty())
        return juce::Result::fail ("Not signed in to vibez.audio.");
    if (! zipFile.existsAsFile() || zipFile.getSize() <= 0)
        return juce::Result::fail ("Project package is empty.");

    const juce::String slug = sanitizeTrackSlug (cloudSlug.isNotEmpty() ? cloudSlug : title);
    const juce::String ts = juce::String (juce::Time::currentTimeMillis());
    const juce::String safeZipName = sanitizeStorageFileName (zipFile.getFileName(), slug + ".zip");

    juce::var saved;
    if (auto r = uploadProjectToCloud (token, zipFile, title.isNotEmpty() ? title : slug, bpm, saved); r.failed())
        return r;

    auto* syncReq = new juce::DynamicObject();
    syncReq->setProperty ("slug", slug);
    syncReq->setProperty ("title", title.isNotEmpty() ? title : slug);
    syncReq->setProperty ("bpm", bpm);
    syncReq->setProperty ("isNewVersion", isNewVersion);
    syncReq->setProperty ("projectId", saved["project"]["id"].toString().isNotEmpty() ? saved["project"]["id"] : saved["id"]);
    juce::var syncResp;
    if (auto r = postApi (apiUrl ("/api/mixx/projects/sync"), token, juce::var (syncReq), syncResp); r.failed())
        return r;

    // Record into Create Version History ledger + local rollback snapshot
    const auto onlineRoot = mixx::platform::projectsOnlineFolder();
    const auto histDir = onlineRoot.getChildFile (".history");
    const auto snapsDir = histDir.getChildFile ("snapshots");
    snapsDir.createDirectory();
    const auto ledger = histDir.getChildFile ("versions.json");

    juce::Array<juce::var> arr;
    if (ledger.existsAsFile())
        if (const auto parsed = juce::JSON::parse (ledger); parsed.isArray())
            for (const auto& v : *parsed.getArray())
                arr.add (v);

    outVersionId = "v" + juce::String (arr.size() + 1);
    const auto snapFile = snapsDir.getChildFile (outVersionId + "_" + ts + "_" + safeZipName);
    zipFile.copyFileTo (snapFile);

    auto* entry = new juce::DynamicObject();
    entry->setProperty ("id", outVersionId);
    entry->setProperty ("author", sess.username.isNotEmpty() ? sess.username : juce::SystemStats::getLogonName());
    entry->setProperty ("action", isNewVersion ? "New version" : "Saved");
    entry->setProperty ("targetName", title.isNotEmpty() ? title : slug);
    entry->setProperty ("summary", (isNewVersion ? "Saved new version to vibez.audio" : "Synced save to vibez.audio")
                                   + (bpm > 20.0 ? (" · " + juce::String ((int) std::round (bpm)) + " BPM") : juce::String()));
    entry->setProperty ("note", syncResp["url"].toString());
    entry->setProperty ("timestamp", juce::Time::getCurrentTime().formatted ("%b %d, %Y · %H:%M"));
    entry->setProperty ("snapshotPath", snapFile.getFullPathName());
    entry->setProperty ("targetPath", onlineRoot.getChildFile (safeZipName).getFullPathName());
    arr.insert (0, juce::var (entry));
    ledger.replaceWithText (juce::JSON::toString (juce::var (arr), false));

    return juce::Result::ok();
}
} // namespace vibezapi

class VibezCreateExplorer final : public juce::Component
{
public:
    struct Callbacks
    {
        std::function<bool (const juce::File& targetFolder, const juce::String& title, juce::File& writtenZip)> onPackageCurrentProject;
        std::function<void (const juce::File& targetFolder, const juce::String& title, std::function<void (bool ok, juce::File writtenZip, juce::String error)> onDone)> onPackageCurrentProjectAsync;
        std::function<void (const juce::File& targetAudio, std::function<void (double)> onProgress, std::function<void (bool ok, juce::String error)> onDone)> onRenderCurrentProjectWav;
        std::function<void (const juce::File& projectFile)> onOpenProject;
        std::function<void (const juce::File& projectFile, const juce::String& cloudSlug, const juce::String& cloudTitle)> onOpenCloudProject;
        std::function<void (const juce::File& audioFile)> onOpenAudioFile;
        std::function<bool (const juce::File& file, juce::Point<int> screenPos, bool isProject)> onDropMediaAtScreenPos;
        std::function<juce::String()> currentProjectName;
        std::function<double()> currentProjectBpm;
        std::function<juce::String()> currentProjectKey;
    };

    struct Metadata
    {
        juce::String name, slug, releaseType = "Album", description, bpm, key, tags, coverPath;
        juce::String visibility = "Private", explicitContent = "No";
        bool creativeCommons = false, freeDownload = false;
        double coverZoom = 1.0;
        double coverOffsetX = 0.0, coverOffsetY = 0.0;
    };

    struct VersionEntry
    {
        juce::String id, author, action, targetName, summary, note, timestamp, snapshotPath, targetPath;
    };

    enum class Page { grid, playlistDetail, form, history };
    enum class FormKind { newPlaylist, editPlaylist, postTrack, editTrack };

    explicit VibezCreateExplorer (Callbacks cb) : callbacks (std::move (cb))
    {
        rootFolder = mixx::platform::projectsOnlineFolder();
        rootFolder.createDirectory();
        currentFolder = rootFolder;
        session = vibezapi::loadSession();

        auto styleLightBtn = [] (juce::TextButton& b) {
            b.setColour (juce::TextButton::buttonColourId, juce::Colour (0xffeef7f1));
            b.setColour (juce::TextButton::textColourOffId, juce::Colour (0xff15151a));
        };
        auto styleGreenBtn = [] (juce::TextButton& b) {
            b.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff00e676));
            b.setColour (juce::TextButton::textColourOffId, juce::Colour (0xff061f11));
        };

        // --- Grid Header Controls ---
        postBtn.setButtonText (juce::String::fromUTF8 ("\xe2\x86\x91 Post"));
        styleGreenBtn (postBtn);
        postBtn.onClick = [this] { openForm (FormKind::postTrack, {}); };
        addAndMakeVisible (postBtn);

        playlistBtn.setButtonText ("+ Playlist");
        styleLightBtn (playlistBtn);
        playlistBtn.onClick = [this] { openForm (FormKind::newPlaylist, {}); };
        addAndMakeVisible (playlistBtn);

        analyticsBtn.setButtonText (session.signedIn ? ("@" + session.username) : "vibez.audio");
        styleLightBtn (analyticsBtn);
        analyticsBtn.onClick = [] { juce::URL ("https://vibez.audio").launchInDefaultBrowser(); };
        addAndMakeVisible (analyticsBtn);

        sortBtn.setButtonText ("Newest");
        styleLightBtn (sortBtn);
        sortBtn.onClick = [this] {
            sortByName = ! sortByName;
            sortBtn.setButtonText (sortByName ? "A-Z" : "Newest");
            rebuildEntries();
        };
        addAndMakeVisible (sortBtn);

        refreshBtn.setButtonText ("Refresh");
        styleLightBtn (refreshBtn);
        refreshBtn.onClick = [this] {
            session = vibezapi::loadSession();
            analyticsBtn.setButtonText (session.signedIn ? ("@" + session.username) : "vibez.audio");
            rebuildEntries();
            fetchCloudAsync();
        };
        addAndMakeVisible (refreshBtn);

        historyBtn.setButtonText ("History");
        styleLightBtn (historyBtn);
        historyBtn.onClick = [this] { openHistory ({}, "All Create Activity"); };
        addAndMakeVisible (historyBtn);

        // --- Version History Controls ---
        historyBackBtn.setButtonText ("Back");
        styleLightBtn (historyBackBtn);
        historyBackBtn.onClick = [this] { showPage (historyReturnPage); };
        addChildComponent (historyBackBtn);

        historyNoteEd.setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xffe6f3eb));
        historyNoteEd.setColour (juce::TextEditor::outlineColourId, juce::Colour (0xffc3dacb));
        historyNoteEd.setColour (juce::TextEditor::textColourId, juce::Colour (0xff111116));
        historyNoteEd.setTextToShowWhenEmpty ("Add a note for this snapshot (what changed, mix notes, etc.)...", juce::Colour (0xff6b7c72));
        historyNoteEd.setIndents (10, 7);
        addChildComponent (historyNoteEd);

        historySnapBtn.setButtonText ("Save snapshot");
        styleGreenBtn (historySnapBtn);
        historySnapBtn.onClick = [this] { saveManualSnapshot(); };
        addChildComponent (historySnapBtn);

        // --- Playlist Detail Controls (matching times like this screenshot) ---
        backToPlaylistsBtn.setButtonText ("< Back to Playlists");
        styleLightBtn (backToPlaylistsBtn);
        backToPlaylistsBtn.onClick = [this] { showPage (Page::grid); };
        addChildComponent (backToPlaylistsBtn);

        detailChangeCoverBtn.setButtonText ("Change cover");
        styleLightBtn (detailChangeCoverBtn);
        detailChangeCoverBtn.onClick = [this] { openForm (FormKind::editPlaylist, activePlaylistDir); };
        addChildComponent (detailChangeCoverBtn);

        detailShareBtn.setButtonText ("Share");
        styleLightBtn (detailShareBtn);
        detailShareBtn.onClick = [this] {
            activePlaylistDir.revealToUser();
            juce::URL ("https://vibez.audio").launchInDefaultBrowser();
        };
        addChildComponent (detailShareBtn);

        detailEditBtn.setButtonText ("Edit");
        styleLightBtn (detailEditBtn);
        detailEditBtn.onClick = [this] { openForm (FormKind::editPlaylist, activePlaylistDir); };
        addChildComponent (detailEditBtn);

        detailInsightsBtn.setButtonText ("History");
        styleLightBtn (detailInsightsBtn);
        detailInsightsBtn.onClick = [this] {
            openHistory (activePlaylistDir, loadMeta (activePlaylistDir, true).name);
        };
        addChildComponent (detailInsightsBtn);

        detailAddTracksBtn.setButtonText ("+ Add tracks");
        styleLightBtn (detailAddTracksBtn);
        detailAddTracksBtn.onClick = [this] {
            currentFolder = activePlaylistDir;
            openForm (FormKind::postTrack, {});
        };
        addChildComponent (detailAddTracksBtn);

        // --- Full-Page Form Controls (Upload track / Edit album — exact screenshot match) ---
        formDeleteBtn.setButtonText ("Delete");
        formDeleteBtn.setColour (juce::TextButton::buttonColourId, juce::Colour (0xffffebee));
        formDeleteBtn.setColour (juce::TextButton::textColourOffId, juce::Colour (0xffc62828));
        formDeleteBtn.onClick = [this] {
            if (formTarget.exists()) formTarget.moveToTrash();
            if (formTarget == activePlaylistDir) activePlaylistDir = juce::File();
            showPage (Page::grid);
            rebuildEntries();
        };
        formSaveBtn.setButtonText ("Save changes");
        styleGreenBtn (formSaveBtn);
        formSaveBtn.onClick = [this] { commitForm(); };
        formCancelBtn.setButtonText ("Cancel");
        styleLightBtn (formCancelBtn);
        formCancelBtn.onClick = [this] { showPage (formKind == FormKind::editPlaylist ? Page::playlistDetail : Page::grid); };
        formCoverBtn.setButtonText ("Choose cover art");
        styleLightBtn (formCoverBtn);
        formCoverBtn.onClick = [this] { pickCoverArt(); };
        formZoomResetBtn.setButtonText ("Reset");
        formZoomResetBtn.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff2c2c34));
        formZoomResetBtn.setColour (juce::TextButton::textColourOffId, juce::Colours::white);
        formZoomResetBtn.onClick = [this] {
            formZoomSlider.setValue (1.0, juce::dontSendNotification);
            formCoverOffsetX = 0.0;
            formCoverOffsetY = 0.0;
            repaint (formCoverBox);
        };
        formZoomSlider.setSliderStyle (juce::Slider::LinearHorizontal);
        formZoomSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        formZoomSlider.setRange (1.0, 2.5, 0.01);
        formZoomSlider.setValue (1.0);
        formZoomSlider.onValueChange = [this] {
            clampCoverOffset (formCoverPreview, formZoomSlider.getValue(), formCoverOffsetX, formCoverOffsetY);
            repaint (formCoverBox);
        };

        formBrowseAudioBtn.setButtonText ("Browse");
        styleGreenBtn (formBrowseAudioBtn);
        formBrowseAudioBtn.onClick = [this] {
            audioChooser = ui::makeFileChooser ("Choose audio or project file", juce::File::getSpecialLocation (juce::File::userMusicDirectory), "*.wav;*.mp3;*.m4a;*.zip;*.mixx;*.flp;*.als;*.lynx");
            audioChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc) {
                const auto f = fc.getResult();
                if (f.existsAsFile())
                {
                    formPickedAudio = f;
                    if (formNameEd.getText().trim().isEmpty())
                        formNameEd.setText (f.getFileNameWithoutExtension(), false);
                    repaint();
                }
            });
        };

        formTypeBox.addItemList ({ "Album", "Playlist", "Single", "EP", "Beat Tape", "Sound Kit" }, 1);
        formVisBox.addItemList ({ "Private", "Public", "Unlisted" }, 1);
        formExplicitBox.addItemList ({ "No", "Yes" }, 1);
        formAllRightsBtn.setButtonText ("All Rights Reserved");
        formAllRightsBtn.setRadioGroupId (0x5652);
        formCCBtn.setButtonText ("Creative Commons");
        formCCBtn.setRadioGroupId (0x5652);
        formFreeDlBtn.setButtonText ("Allow free downloads");
        for (auto* tb : { &formAllRightsBtn, &formCCBtn, &formFreeDlBtn })
        {
            tb->setColour (juce::ToggleButton::textColourId, juce::Colour (0xff111116));
            tb->setColour (juce::ToggleButton::tickDisabledColourId, juce::Colour (0xff4a5568));
        }

        for (auto* ed : { &formNameEd, &formSlugEd, &formDescEd, &formTagsEd, &formBpmEd, &formKeyEd })
        {
            ed->setColour (juce::TextEditor::backgroundColourId, juce::Colour (0xffe6f3eb));
            ed->setColour (juce::TextEditor::outlineColourId, juce::Colour (0xffc3dacb));
            ed->setColour (juce::TextEditor::textColourId, juce::Colour (0xff111116));
            formContent.addAndMakeVisible (*ed);
        }
        formNameEd.setTextToShowWhenEmpty ("Track or playlist name", juce::Colour (0xff7b8d83));
        formDescEd.setMultiLine (true);
        formDescEd.setReturnKeyStartsNewLine (true);
        formDescEd.setTextToShowWhenEmpty ("Created with mixx", juce::Colour (0xff7b8d83));
        formTagsEd.setTextToShowWhenEmpty ("Add genres, moods, tags...", juce::Colour (0xff7b8d83));
        formBpmEd.setTextToShowWhenEmpty ("147", juce::Colour (0xff7b8d83));
        formKeyEd.setTextToShowWhenEmpty ("e.g. Am", juce::Colour (0xff7b8d83));

        for (auto* c : std::initializer_list<juce::Component*> {
                 &formDeleteBtn, &formSaveBtn, &formCancelBtn, &formCoverBtn, &formZoomResetBtn, &formZoomSlider })
            addChildComponent (*c);
        for (auto* c : std::initializer_list<juce::Component*> {
                 &formBrowseAudioBtn, &formTypeBox, &formVisBox, &formExplicitBox, &formAllRightsBtn, &formCCBtn, &formFreeDlBtn })
            formContent.addAndMakeVisible (*c);

        static const char* kQuickTags[14] = {
            "hip-hop", "trap", "melodic", "energetic", "experimental", "alternative", "chill",
            "dreamy", "atmospheric", "cloud rap", "dark", "edm", "hyperpop", "rage"
        };
        for (int i = 0; i < 14; ++i)
        {
            auto b = std::make_unique<juce::TextButton> (kQuickTags[i]);
            styleLightBtn (*b);
            b->onClick = [this, tag = juce::String (kQuickTags[i])] {
                auto cur = formTagsEd.getText().trim();
                if (! cur.containsIgnoreCase (tag))
                    formTagsEd.setText (cur.isEmpty() ? tag : (cur + ", " + tag), false);
            };
            formContent.addAndMakeVisible (*b);
            tagButtons.push_back (std::move (b));
        }
        formViewport.setViewedComponent (&formContent, false);
        formViewport.setScrollBarsShown (true, false);
        addChildComponent (formViewport);

        gridCanvas = std::make_unique<GridCanvas> (*this);
        gridViewport.setViewedComponent (gridCanvas.get(), false);
        gridViewport.setScrollBarsShown (true, false);
        addAndMakeVisible (gridViewport);

        detailCanvas = std::make_unique<DetailTrackList> (*this);
        detailViewport.setViewedComponent (detailCanvas.get(), false);
        detailViewport.setScrollBarsShown (true, false);
        addChildComponent (detailViewport);

        historyCanvas = std::make_unique<HistoryCanvas> (*this);
        historyViewport.setViewedComponent (historyCanvas.get(), false);
        historyViewport.setScrollBarsShown (true, false);
        addChildComponent (historyViewport);

        rebuildEntries();
        fetchCloudAsync();
        setSize (1020, 680);
    }

    struct Entry
    {
        juce::File file;
        juce::String cloudId;
        juce::String directDownloadUrl;
        juce::String coverUrl;
        bool isPlaylist = false;
        bool isCloud = false;
        int trackCount = 0;
        juce::String subtitle;
        Metadata meta;
        juce::Image cover;
        juce::int64 modifiedMs = 0;
    };

    static juce::File metaFileFor (const juce::File& target, bool isPlaylist)
    {
        return isPlaylist ? target.getChildFile (".vibez.json")
                          : target.getSiblingFile (target.getFileName() + ".vibez.json");
    }

    static Metadata loadMeta (const juce::File& target, bool isPlaylist)
    {
        Metadata m;
        m.name = isPlaylist ? target.getFileName() : target.getFileNameWithoutExtension();
        m.slug = m.name.toLowerCase().replace (" ", "-");
        m.releaseType = isPlaylist ? "Album" : "Single";
        const auto mf = metaFileFor (target, isPlaylist);
        if (mf.existsAsFile())
        {
            const auto v = juce::JSON::parse (mf);
            if (v.isObject())
            {
                if (auto s = v["name"].toString(); s.isNotEmpty()) m.name = s;
                if (auto s = v["slug"].toString(); s.isNotEmpty()) m.slug = s;
                if (auto s = v["releaseType"].toString(); s.isNotEmpty()) m.releaseType = s;
                m.description = v["description"].toString();
                m.bpm = v["bpm"].toString();
                m.key = v["key"].toString();
                m.tags = v["tags"].toString();
                m.coverPath = v["coverPath"].toString();
                if (auto s = v["visibility"].toString(); s.isNotEmpty()) m.visibility = s;
                if (auto s = v["explicit"].toString(); s.isNotEmpty()) m.explicitContent = s;
                m.creativeCommons = (bool) v["creativeCommons"];
                m.freeDownload = (bool) v["freeDownload"];
                if (! v["coverZoom"].isVoid()) m.coverZoom = (double) v["coverZoom"];
                if (! v["coverOffsetX"].isVoid()) m.coverOffsetX = (double) v["coverOffsetX"];
                if (! v["coverOffsetY"].isVoid()) m.coverOffsetY = (double) v["coverOffsetY"];
            }
        }
        return m;
    }

    static void saveMeta (const juce::File& target, bool isPlaylist, const Metadata& m)
    {
        auto* o = new juce::DynamicObject();
        o->setProperty ("name", m.name);
        o->setProperty ("slug", m.slug);
        o->setProperty ("releaseType", m.releaseType);
        o->setProperty ("description", m.description);
        o->setProperty ("bpm", m.bpm);
        o->setProperty ("key", m.key);
        o->setProperty ("tags", m.tags);
        o->setProperty ("coverPath", m.coverPath);
        o->setProperty ("visibility", m.visibility);
        o->setProperty ("explicit", m.explicitContent);
        o->setProperty ("creativeCommons", m.creativeCommons);
        o->setProperty ("freeDownload", m.freeDownload);
        o->setProperty ("coverZoom", m.coverZoom);
        o->setProperty ("coverOffsetX", m.coverOffsetX);
        o->setProperty ("coverOffsetY", m.coverOffsetY);
        metaFileFor (target, isPlaylist).replaceWithText (juce::JSON::toString (juce::var (o)));
    }

    void fetchCloudAsync()
    {
        if (! session.signedIn)
        {
            statusText = "Sign in to vibez.audio to view your online projects & stems.";
            rebuildEntries();
            return;
        }
        statusText = "Loading your online projects & stems from vibez.audio...";
        repaint();
        auto sess = session;
        std::thread ([safe = juce::Component::SafePointer<VibezCreateExplorer> (this), sess] () mutable {
            std::vector<Entry> found;
            juce::String err;

            const auto token = vibezapi::bearerToken (sess);
            if (token.isNotEmpty())
            {
                juce::var resp;
                const auto r = vibezapi::postApi (vibezapi::apiUrl ("/api/mixx/projects/list"), token, {}, resp);
                if (r.wasOk())
                {
                    auto ingestList = [&] (const juce::var& listVar, bool isPlaylist) {
                        auto* arr = listVar.getArray();
                        if (arr == nullptr) return;
                        for (const auto& item : *arr)
                        {
                            if (! item.isObject()) continue;
                            Entry e;
                            e.isCloud = true;
                            e.isPlaylist = isPlaylist;
                            e.cloudId = item["id"].toString().isNotEmpty() ? item["id"].toString() : item["slug"].toString();
                            const auto stemsUrl = item["stems_url"].toString();
                            const auto projUrl  = item["project_url"].toString();
                            const auto audioUrl = item["preview_url"].toString().isNotEmpty() ? item["preview_url"].toString()
                                                : item["audio_url"].toString();
                            e.directDownloadUrl = stemsUrl.isNotEmpty() ? stemsUrl : (projUrl.isNotEmpty() ? projUrl : audioUrl);
                            e.meta.name = item["title"].toString().isNotEmpty() ? item["title"].toString() : e.cloudId;
                            e.meta.description = item["description"].toString();
                            e.meta.visibility = item["visibility"].toString().isNotEmpty()
                                                    ? item["visibility"].toString()
                                                    : juce::String ((bool) item["is_private"] ? "Private" : "Public");
                            e.meta.coverZoom = item["cover_zoom"].isVoid() ? 1.0 : (double) item["cover_zoom"];
                            e.meta.coverOffsetX = (double) item["cover_pan_x"] / 100.0;
                            e.meta.coverOffsetY = (double) item["cover_pan_y"] / 100.0;
                            e.coverUrl = item["cover_url"].toString().isNotEmpty() ? item["cover_url"].toString() : item["image_url"].toString();
                            const juce::String visLabel = e.meta.visibility.substring (0, 1).toUpperCase() + e.meta.visibility.substring (1).toLowerCase();
                            if (isPlaylist)
                            {
                                const auto kind = item["group_type"].toString().isNotEmpty() ? item["group_type"].toString() : juce::String ("Playlist");
                                e.meta.releaseType = kind;
                                if (auto* ts = item["track_slugs"].getArray()) e.trackCount = ts->size();
                                e.subtitle = kind + juce::String::fromUTF8 ("  \xc2\xb7  ") + visLabel
                                           + (e.trackCount > 0 ? (juce::String::fromUTF8 ("  \xc2\xb7  ") + juce::String (e.trackCount) + (e.trackCount == 1 ? " track" : " tracks")) : juce::String());
                            }
                            else
                            {
                                const auto bpmVal = item["bpm"].toString();
                                e.meta.bpm = (bpmVal.isNotEmpty() && bpmVal != "0") ? (bpmVal + "bpm") : juce::String();
                                e.meta.key = item["musical_key"].toString();
                                const juce::String kindTag = (stemsUrl.isNotEmpty() || projUrl.isNotEmpty()) ? "Stems" : "Track";
                                e.subtitle = juce::String::fromUTF8 ("vibez.audio  \xc2\xb7  ") + kindTag
                                           + juce::String::fromUTF8 ("  \xc2\xb7  ") + visLabel
                                           + (e.meta.bpm.isNotEmpty() ? (juce::String::fromUTF8 ("  \xc2\xb7  ") + e.meta.bpm) : juce::String());
                            }
                            e.modifiedMs = juce::Time::fromISO8601 (item["updated_at"].toString()).toMilliseconds();
                            if (e.modifiedMs <= 0)
                                e.modifiedMs = juce::Time::fromISO8601 (item["created_at"].toString()).toMilliseconds();
                            found.push_back (std::move (e));
                        }
                    };
                    ingestList (resp["tracks"], false);
                    ingestList (resp["projects"], false);
                    ingestList (resp["playlists"], true);
                }
                else
                {
                    err = r.getErrorMessage();
                }
            }

            struct CoverJob { juce::String cloudId; bool isPlaylist; juce::String url; };
            std::vector<CoverJob> coverJobs;
            for (const auto& e : found)
                if (e.coverUrl.isNotEmpty())
                    coverJobs.push_back ({ e.cloudId, e.isPlaylist, e.coverUrl });

            juce::MessageManager::callAsync ([safe, found = std::move (found), err, sess] () mutable {
                if (safe == nullptr) return;
                safe->session = sess;
                safe->cloudItems = std::move (found);
                safe->statusText = err.isEmpty()
                                       ? ("Connected as @" + safe->session.username + " (" + juce::String ((int) safe->cloudItems.size()) + " items on vibez.audio)")
                                       : ("Could not load online items (" + err + ")");
                safe->rebuildEntries();
            });

            // Stream cover art in the background so the grid appears immediately
            auto fetchImg = [] (juce::String urlStr) -> juce::Image {
                urlStr = urlStr.trim();
                if (urlStr.isEmpty()) return {};
                if (urlStr.startsWith ("./")) urlStr = "https://vibez.audio/" + urlStr.substring (2);
                else if (urlStr.startsWith ("/")) urlStr = "https://vibez.audio" + urlStr;
                if (! urlStr.startsWith ("http://") && ! urlStr.startsWith ("https://")) return {};
                int c = 0;
                auto opts = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                .withNumRedirectsToFollow (4)
                                .withConnectionTimeoutMs (8000)
                                .withStatusCode (&c);
                if (auto s = juce::URL::createWithoutParsing (urlStr).createInputStream (opts); s != nullptr && c == 200)
                {
                    juce::MemoryBlock imgBytes;
                    s->readIntoMemoryBlock (imgBytes, 8 * 1024 * 1024);
                    if (imgBytes.getSize() > 0)
                        return juce::ImageFileFormat::loadFrom (imgBytes.getData(), imgBytes.getSize());
                }
                return {};
            };
            for (const auto& job : coverJobs)
            {
                if (safe == nullptr) break;
                auto img = fetchImg (job.url);
                if (! img.isValid()) continue;
                juce::MessageManager::callAsync ([safe, id = job.cloudId, isPl = job.isPlaylist, img = std::move (img)] () mutable {
                    if (safe == nullptr) return;
                    for (auto& c : safe->cloudItems)
                        if (c.cloudId == id && c.isPlaylist == isPl)
                            c.cover = img;
                    for (auto& it : safe->items)
                        if (it.isCloud && it.cloudId == id && it.isPlaylist == isPl)
                            it.cover = img;
                    if (safe->gridCanvas != nullptr)
                        safe->gridCanvas->repaint();
                });
            }
        }).detach();
    }

    void rebuildEntries()
    {
        items.clear();

        // Cloud tracks & playlists from vibez.audio
        juce::StringArray cloudNames;
        for (const auto& c : cloudItems)
        {
            items.push_back (c);
            cloudNames.addIfNotAlreadyThere (c.meta.name.toLowerCase());
        }

        // Local playlists & tracks saved in ~/Documents/vibez.audio
        if (rootFolder.isDirectory())
        {
            for (const auto& dir : rootFolder.findChildFiles (juce::File::findDirectories, false))
            {
                const auto name = dir.getFileName();
                if (name.startsWithChar ('.') || name.equalsIgnoreCase ("Cloud Downloads"))
                    continue;
                Entry e;
                e.file = dir;
                e.isPlaylist = true;
                e.meta = loadMeta (dir, true);
                if (e.meta.coverPath.isNotEmpty() && juce::File (e.meta.coverPath).existsAsFile())
                    e.cover = juce::ImageFileFormat::loadFrom (juce::File (e.meta.coverPath));
                e.trackCount = dir.findChildFiles (juce::File::findFiles, false, "*.zip;*.lynx;*.mixx;*.flp;*.als;*.wav;*.mp3;*.m4a").size();
                e.subtitle = e.meta.releaseType + juce::String::fromUTF8 ("  \xc2\xb7  Local  \xc2\xb7  ")
                           + juce::String (e.trackCount) + (e.trackCount == 1 ? " track" : " tracks");
                e.modifiedMs = dir.getLastModificationTime().toMilliseconds();
                items.push_back (std::move (e));
            }
            for (const auto& f : rootFolder.findChildFiles (juce::File::findFiles, false))
            {
                if (! isProjectFile (f)) continue;
                Entry e;
                e.file = f;
                e.meta = loadMeta (f, false);
                if (cloudNames.contains (e.meta.name.toLowerCase()))
                    continue;
                if (e.meta.coverPath.isNotEmpty() && juce::File (e.meta.coverPath).existsAsFile())
                    e.cover = juce::ImageFileFormat::loadFrom (juce::File (e.meta.coverPath));
                e.subtitle = juce::String::fromUTF8 ("Local  \xc2\xb7  ") + e.meta.visibility
                           + (e.meta.bpm.isNotEmpty() ? (juce::String::fromUTF8 ("  \xc2\xb7  ") + e.meta.bpm + "bpm") : juce::String());
                e.modifiedMs = f.getLastModificationTime().toMilliseconds();
                items.push_back (std::move (e));
            }
        }

        std::stable_sort (items.begin(), items.end(), [this] (const Entry& a, const Entry& b) {
            if (sortByName) return a.meta.name.compareIgnoreCase (b.meta.name) < 0;
            return a.modifiedMs > b.modifiedMs;
        });

        // Detail tracks if inside a playlist
        detailTracks.clear();
        if (activePlaylistDir.isDirectory())
        {
            for (const auto& f : activePlaylistDir.findChildFiles (juce::File::findFiles, false))
            {
                if (! isProjectFile (f)) continue;
                Entry e;
                e.file = f;
                e.meta = loadMeta (f, false);
                if (e.meta.coverPath.isNotEmpty() && juce::File (e.meta.coverPath).existsAsFile())
                    e.cover = juce::ImageFileFormat::loadFrom (juce::File (e.meta.coverPath));
                detailTracks.push_back (std::move (e));
            }
        }

        layoutScrollAreas();
        repaint();
    }

    void showPage (Page p)
    {
        page = p;
        const bool isGrid = (p == Page::grid);
        const bool isDetail = (p == Page::playlistDetail);
        const bool isForm = (p == Page::form);
        const bool isHistory = (p == Page::history);

        for (auto* c : std::initializer_list<juce::Component*> { &historyBtn, &analyticsBtn, &sortBtn, &refreshBtn })
            c->setVisible (false);
        for (auto* c : std::initializer_list<juce::Component*> { &postBtn, &playlistBtn, &gridViewport })
            c->setVisible (isGrid);
        for (auto* c : std::initializer_list<juce::Component*> { &backToPlaylistsBtn, &detailChangeCoverBtn, &detailShareBtn, &detailEditBtn, &detailInsightsBtn, &detailAddTracksBtn, &detailViewport })
            c->setVisible (isDetail);
        for (auto* c : std::initializer_list<juce::Component*> { &formDeleteBtn, &formSaveBtn, &formCancelBtn, &formCoverBtn, &formZoomResetBtn, &formZoomSlider, &formViewport })
            c->setVisible (isForm);
        for (auto* c : std::initializer_list<juce::Component*> { &historyBackBtn, &historyNoteEd, &historySnapBtn, &historyViewport })
            c->setVisible (isHistory);

        if (isForm)
        {
            const bool isTrack = (formKind == FormKind::postTrack || formKind == FormKind::editTrack);
            formDeleteBtn.setVisible (formKind == FormKind::editPlaylist || formKind == FormKind::editTrack);
            formBrowseAudioBtn.setVisible (formKind == FormKind::postTrack);
            formTypeBox.setVisible (! isTrack);
            formBpmEd.setVisible (isTrack);
            formKeyEd.setVisible (isTrack);
            formVisBox.setVisible (isTrack);
            formExplicitBox.setVisible (isTrack);
            formAllRightsBtn.setVisible (isTrack);
            formCCBtn.setVisible (isTrack);
            formFreeDlBtn.setVisible (isTrack);
        }

        resized();
        repaint();
    }

    void openForm (FormKind kind, const juce::File& target)
    {
        formKind = kind;
        formTarget = target;
        formPickedAudio = juce::File();
        Metadata m;
        if (kind == FormKind::editPlaylist)
            m = loadMeta (target, true);
        else if (kind == FormKind::editTrack)
            m = loadMeta (target, false);
        else if (kind == FormKind::postTrack)
        {
            m.name = callbacks.currentProjectName ? callbacks.currentProjectName() : juce::String ("mixx track");
            m.slug = "track-" + juce::String (juce::Time::currentTimeMillis());
            m.description = "Created with mixx";
            m.bpm = callbacks.currentProjectBpm ? juce::String ((int) std::round (callbacks.currentProjectBpm())) : juce::String ("140");
        }
        else
        {
            m.name = "";
            m.slug = "new-playlist";
            m.releaseType = "Album";
        }

        formNameEd.setText (m.name, false);
        formSlugEd.setText (m.slug, false);
        formTypeBox.setText (m.releaseType, juce::dontSendNotification);
        formDescEd.setText (m.description, false);
        formTagsEd.setText (m.tags, false);
        formBpmEd.setText (m.bpm, false);
        formKeyEd.setText (m.key, false);
        formVisBox.setText (m.visibility, juce::dontSendNotification);
        formExplicitBox.setText (m.explicitContent, juce::dontSendNotification);
        formAllRightsBtn.setToggleState (! m.creativeCommons, juce::dontSendNotification);
        formCCBtn.setToggleState (m.creativeCommons, juce::dontSendNotification);
        formFreeDlBtn.setToggleState (m.freeDownload, juce::dontSendNotification);
        formZoomSlider.setValue (juce::jlimit (1.0, 2.5, m.coverZoom), juce::dontSendNotification);
        formCoverPath = m.coverPath;
        formCoverPreview = (formCoverPath.isNotEmpty() && juce::File (formCoverPath).existsAsFile())
                               ? juce::ImageFileFormat::loadFrom (juce::File (formCoverPath))
                               : juce::Image {};
        formCoverOffsetX = m.coverOffsetX;
        formCoverOffsetY = m.coverOffsetY;
        clampCoverOffset (formCoverPreview, formZoomSlider.getValue(), formCoverOffsetX, formCoverOffsetY);
        draggingCover = false;
        showPage (Page::form);
    }

    void commitForm()
    {
        Metadata m;
        m.name = formNameEd.getText().trim();
        m.slug = formSlugEd.getText().trim();
        m.releaseType = formTypeBox.getText();
        m.description = formDescEd.getText().trim();
        m.tags = formTagsEd.getText().trim();
        m.bpm = formBpmEd.getText().trim();
        m.key = formKeyEd.getText().trim();
        m.visibility = formVisBox.getText();
        m.explicitContent = formExplicitBox.getText();
        m.creativeCommons = formCCBtn.getToggleState();
        m.freeDownload = formFreeDlBtn.getToggleState();
        m.coverPath = formCoverPath;
        m.coverZoom = formZoomSlider.getValue();
        m.coverOffsetX = formCoverOffsetX;
        m.coverOffsetY = formCoverOffsetY;

        if (formKind == FormKind::newPlaylist)
        {
            if (m.name.isEmpty()) m.name = "Untitled Playlist";
            const auto dir = rootFolder.getChildFile (juce::File::createLegalFileName (m.name));
            dir.createDirectory();
            saveMeta (dir, true, m);
            recordVersion (dir, "Created", m.name, m.releaseType + " · " + m.visibility, m.description, {});
            activePlaylistDir = dir;
            rebuildEntries();
            showPage (Page::playlistDetail);
            return;
        }
        if (formKind == FormKind::editPlaylist)
        {
            saveMeta (formTarget, true, m);
            recordVersion (formTarget, "Edited", m.name, "Updated album metadata / cover", m.description, {});
            rebuildEntries();
            showPage (Page::playlistDetail);
            return;
        }
        if (formKind == FormKind::editTrack)
        {
            saveMeta (formTarget, false, m);
            juce::String sum;
            if (m.bpm.isNotEmpty()) sum << m.bpm << " BPM";
            if (m.key.isNotEmpty()) sum << (sum.isNotEmpty() ? " · " : "") << m.key;
            if (m.tags.isNotEmpty()) sum << (sum.isNotEmpty() ? " · " : "") << m.tags;
            recordVersion (formTarget, "Edited", m.name, sum.isNotEmpty() ? sum : juce::String ("Updated track metadata"), m.description, formTarget);
            rebuildEntries();
            showPage (activePlaylistDir.isDirectory() ? Page::playlistDetail : Page::grid);
            return;
        }
        if (formKind == FormKind::postTrack)
        {
            if (m.name.isEmpty()) m.name = "mixx track";
            const auto destFolder = currentFolder.isDirectory() ? currentFolder : rootFolder;
            juce::File writtenZip;
            bool ok = false;
            if (formPickedAudio.existsAsFile())
            {
                writtenZip = destFolder.getChildFile (formPickedAudio.getFileName());
                ok = formPickedAudio.copyFileTo (writtenZip);
            }
            else if (callbacks.onPackageCurrentProject)
            {
                ok = callbacks.onPackageCurrentProject (destFolder, m.name, writtenZip);
            }
            if (ok && writtenZip.existsAsFile())
            {
                saveMeta (writtenZip, false, m);
                juce::String sum;
                if (m.bpm.isNotEmpty()) sum << m.bpm << " BPM";
                if (m.key.isNotEmpty()) sum << (sum.isNotEmpty() ? " · " : "") << m.key;
                if (m.tags.isNotEmpty()) sum << (sum.isNotEmpty() ? " · " : "") << m.tags;
                recordVersion (writtenZip, "Added", m.name, sum.isNotEmpty() ? sum : juce::String ("Saved track snapshot"), m.description, writtenZip);
                // Upload to live vibez.audio cloud in background when signed in!
                if (session.signedIn)
                {
                    statusText = "Uploading \"" + m.name + "\" to vibez.audio...";
                    auto sess = session;
                    const auto title = m.name;
                    vibezapi::CloudUploadMeta uploadMeta;
                    uploadMeta.title = m.name;
                    uploadMeta.slug = m.slug;
                    uploadMeta.description = m.description;
                    uploadMeta.tags = m.tags;
                    uploadMeta.key = m.key;
                    uploadMeta.visibility = m.visibility;
                    uploadMeta.bpm = m.bpm.getDoubleValue() > 20.0 ? m.bpm.getDoubleValue() : 140.0;
                    uploadMeta.freeDownload = m.freeDownload;
                    if (m.coverPath.isNotEmpty())
                        uploadMeta.coverFile = juce::File (m.coverPath);
                    uploadMeta.coverZoom = m.coverZoom;
                    uploadMeta.coverOffsetX = m.coverOffsetX;
                    uploadMeta.coverOffsetY = m.coverOffsetY;

                    std::thread ([safe = juce::Component::SafePointer<VibezCreateExplorer> (this), sess, writtenZip, title, uploadMeta] () mutable {
                        juce::Result res = juce::Result::fail ("Unsupported session.");
                        const auto sec = vibezapi::bearerToken (sess);
                        if (sec.isNotEmpty() && writtenZip.hasFileExtension ("zip"))
                        {
                            juce::var saved;
                            res = vibezapi::uploadProjectToCloud (sec, writtenZip, title, uploadMeta.bpm, saved);
                        }
                        else if (sec.isEmpty())
                        {
                            res = juce::Result::fail ("Sign in to vibez.audio to upload.");
                        }
                        juce::MessageManager::callAsync ([safe, res, title, sess] {
                            if (safe == nullptr) return;
                            safe->session = sess;
                            safe->statusText = res.wasOk() ? ("Uploaded \"" + title + "\" to vibez.audio!") : ("Saved locally (" + res.getErrorMessage() + ")");
                            if (res.wasOk()) safe->fetchCloudAsync();
                            safe->repaint();
                        });
                    }).detach();
                }
            }
            rebuildEntries();
            showPage (activePlaylistDir.isDirectory() ? Page::playlistDetail : Page::grid);
        }
    }

    void paint (juce::Graphics& g) override
    {
        g.setGradientFill (juce::ColourGradient (juce::Colour (0xffdef9e7), 0.0f, 0.0f,
                                                 juce::Colour (0xffffffff), 0.0f, 260.0f, false));
        g.fillAll();

        if (page == Page::grid)
        {
            g.setColour (juce::Colour (0xff111116));
            g.setFont (theme::font (28.0f, true));
            g.drawText ("Create", 24, 18, 220, 34, juce::Justification::centredLeft);

            g.setColour (juce::Colour (0xff55645c));
            g.setFont (theme::font (13.0f, false));
            g.drawText (statusText.isNotEmpty() ? statusText : juce::String ("Upload audio & save mixx projects directly to vibez.audio."),
                        24, 54, 620, 20, juce::Justification::centredLeft);

            g.setColour (juce::Colour (0xff111116));
            g.setFont (theme::font (16.0f, true));
            g.drawText ("Your music", 24, 96, 100, 24, juce::Justification::centredLeft);
            g.setColour (juce::Colour (0xff6e7b74));
            g.setFont (theme::font (14.0f, true));
            g.drawText (juce::String ((int) items.size()), 122, 97, 60, 22, juce::Justification::centredLeft);
            return;
        }

        if (page == Page::playlistDetail)
        {
            const auto pm = loadMeta (activePlaylistDir, true);
            const auto cov = juce::Rectangle<int> (28, 56, 236, 236);
            if (pm.coverPath.isNotEmpty() && juce::File (pm.coverPath).existsAsFile())
                drawCoverArt (g, juce::ImageFileFormat::loadFrom (juce::File (pm.coverPath)), cov, pm.coverZoom, pm.coverOffsetX, pm.coverOffsetY);
            else
            {
                g.setColour (juce::Colour (0xffaaff9b));
                g.fillRect (cov);
            }
            g.setColour (juce::Colour (0x18000000));
            g.drawRect (cov, 1);

            const int rx = 294;
            g.setColour (juce::Colour (0xff5c6c63));
            g.setFont (theme::font (12.0f, true));
            g.drawText (pm.releaseType + juce::String::fromUTF8 ("  \xc2\xb7  ") + pm.visibility, rx, 58, 300, 18, juce::Justification::centredLeft);

            g.setColour (juce::Colour (0xff111116));
            g.setFont (theme::font (28.0f, true));
            g.drawText (pm.name, rx, 78, 520, 36, juce::Justification::centredLeft);

            g.setColour (juce::Colour (0xff4b5b52));
            g.setFont (theme::font (12.0f, false));
            g.drawText ("Created by " + (session.username.isNotEmpty() ? session.username : juce::String ("you")), rx, 118, 300, 18, juce::Justification::centredLeft);

            g.setColour (juce::Colour (0xff5f6e66));
            g.setFont (theme::font (13.0f, true));
            g.drawText (juce::String ((int) detailTracks.size()) + (detailTracks.size() == 1 ? " track" : " tracks"), rx, 140, 200, 18, juce::Justification::centredLeft);

            g.setColour (juce::Colour (0xff5c6c63));
            g.setFont (theme::font (12.0f, false));
            g.drawText ("Click + Add tracks to save your current mixx project into this playlist", rx, 272, 460, 18, juce::Justification::centredLeft);

            g.setColour (juce::Colour (0xff3a4840));
            g.setFont (theme::font (13.0f, true));
            g.drawText (juce::String ((int) detailTracks.size()) + " playable tracks", 28, 348, 220, 20, juce::Justification::centredLeft);
            return;
        }

        if (page == Page::form)
        {
            g.setColour (juce::Colour (0xff111116));
            g.setFont (theme::font (26.0f, true));
            const juce::String heading = formKind == FormKind::newPlaylist ? "Create playlist"
                                       : formKind == FormKind::editPlaylist ? "Edit album"
                                       : formKind == FormKind::postTrack ? "Upload track"
                                       : "Edit track";
            g.drawText (heading, 24, 18, 360, 34, juce::Justification::centredLeft);

            // Left cover art square + dark zoom bar (exact screenshot match)
            if (formCoverPreview.isValid())
                drawCoverArt (g, formCoverPreview, formCoverBox, formZoomSlider.getValue(), formCoverOffsetX, formCoverOffsetY);
            else
            {
                const bool isTr = (formKind == FormKind::postTrack || formKind == FormKind::editTrack);
                g.setGradientFill (juce::ColourGradient (juce::Colour (isTr ? 0xffef2b2d : 0xffa8ff9e), formCoverBox.toFloat().getTopLeft(),
                                                         juce::Colour (isTr ? 0xff2b7a1e : 0xff8df5b5), formCoverBox.toFloat().getBottomRight(), false));
                g.fillRect (formCoverBox);
            }
            g.setColour (juce::Colour (0x24000000));
            g.drawRect (formCoverBox, 1);
            g.setColour (juce::Colour (0xd8111312));
            g.fillRect (formZoomBarBounds());
            g.setColour (juce::Colour (0xff00c864));
            g.setFont (theme::font (11.0f, false));
            g.drawText (juce::String::fromUTF8 ("Drag to move  \xc2\xb7  slider to zoom"), formCoverBox.getX(), formCoverBox.getBottom() + 6, formCoverBox.getWidth(), 16, juce::Justification::centred);
            return;
        }

        if (page == Page::history)
        {
            icons::drawGoogle (g, 0xe8b3, { 24.0f, 18.0f, 28.0f, 28.0f }, juce::Colour (0xff111116));
            g.setColour (juce::Colour (0xff111116));
            g.setFont (theme::font (24.0f, true));
            g.drawText ("Version history", 58, 16, 260, 32, juce::Justification::centredLeft);

            g.setColour (juce::Colour (0xff55645c));
            g.setFont (theme::font (13.0f, false));
            g.drawText (historyScopeTitle + juce::String::fromUTF8 ("  \xc2\xb7  ") + juce::String ((int) historyEntries.size()) + " versions  \xc2\xb7  Track edits, notes & rollbacks",
                        24, 52, getWidth() - 160, 20, juce::Justification::centredLeft);
        }
    }

    void resized() override
    {
        const int w = getWidth(), h = getHeight();
        // Grid
        playlistBtn.setBounds (w - 118, 20, 94, 34);
        postBtn.setBounds (w - 208, 20, 82, 34);
        refreshBtn.setBounds (w - 92, 92, 68, 30);
        sortBtn.setBounds (w - 178, 92, 80, 30);
        historyBtn.setBounds (w - 264, 92, 80, 30);
        analyticsBtn.setBounds (w - 386, 92, 116, 30);
        gridViewport.setBounds (24, 134, w - 48, h - 148);

        // History page
        historyBackBtn.setBounds (w - 104, 18, 80, 32);
        historyNoteEd.setBounds (24, 82, w - 186, 34);
        historySnapBtn.setBounds (w - 154, 82, 130, 34);
        historyViewport.setBounds (24, 128, w - 48, h - 142);

        // Playlist detail
        backToPlaylistsBtn.setBounds (w - 160, 16, 136, 28);
        detailChangeCoverBtn.setBounds (28, 302, 236, 32);
        const int rx = 294, bw = 128;
        detailShareBtn.setBounds (rx, 178, bw, 32);
        detailEditBtn.setBounds (rx + bw + 8, 178, bw, 32);
        detailInsightsBtn.setBounds (rx + (bw + 8) * 2, 178, bw, 32);
        detailAddTracksBtn.setBounds (rx, 222, bw * 3 + 16, 36);
        detailViewport.setBounds (28, 374, w - 56, h - 388);

        // Full-page form
        formCancelBtn.setBounds (w - 100, 18, 76, 34);
        formSaveBtn.setBounds (w - 224, 18, 116, 34);
        formDeleteBtn.setBounds (w - 308, 18, 76, 34);
        formCoverBox = { 24, 72, 310, 310 };
        formZoomSlider.setBounds (formCoverBox.getX() + 18, formCoverBox.getBottom() - 38, formCoverBox.getWidth() - 96, 20);
        formZoomResetBtn.setBounds (formCoverBox.getRight() - 72, formCoverBox.getBottom() - 40, 56, 24);
        formCoverBtn.setBounds (formCoverBox.getX() + 75, formCoverBox.getBottom() + 26, 160, 32);

        const int fx = 364, fw = std::max (360, w - fx - 24);
        formViewport.setBounds (fx, 68, fw, h - 80);
        formContent.layoutFields (fw - 14, formKind == FormKind::postTrack || formKind == FormKind::editTrack, formKind == FormKind::postTrack,
                                  formBrowseAudioBtn, formNameEd, formSlugEd, formTypeBox, formDescEd, formTagsEd, tagButtons,
                                  formBpmEd, formKeyEd, formVisBox, formExplicitBox, formAllRightsBtn, formCCBtn, formFreeDlBtn,
                                  formPickedAudio.existsAsFile() ? formPickedAudio.getFileName() : juce::String ("Current open mixx project (.zip)"));
        layoutScrollAreas();
    }

    void mouseMove (const juce::MouseEvent& e) override
    {
        updateCoverCursor (e.getPosition());
    }

    void mouseExit (const juce::MouseEvent&) override
    {
        if (! draggingCover)
            setMouseCursor (juce::MouseCursor::NormalCursor);
    }

    void mouseDown (const juce::MouseEvent& e) override
    {
        if (page == Page::form && formCoverPreview.isValid()
            && formCoverBox.contains (e.getPosition()) && ! formZoomBarBounds().contains (e.getPosition()))
        {
            draggingCover = true;
            coverDragStartPos = e.position;
            coverDragStartOffsetX = formCoverOffsetX;
            coverDragStartOffsetY = formCoverOffsetY;
            setMouseCursor (juce::MouseCursor::DraggingHandCursor);
        }
    }

    void mouseDrag (const juce::MouseEvent& e) override
    {
        if (draggingCover && formCoverBox.getWidth() > 0 && formCoverBox.getHeight() > 0)
        {
            const double dx = (double) (e.position.x - coverDragStartPos.x) / (double) formCoverBox.getWidth();
            const double dy = (double) (e.position.y - coverDragStartPos.y) / (double) formCoverBox.getHeight();
            formCoverOffsetX = coverDragStartOffsetX + dx;
            formCoverOffsetY = coverDragStartOffsetY + dy;
            clampCoverOffset (formCoverPreview, formZoomSlider.getValue(), formCoverOffsetX, formCoverOffsetY);
            repaint (formCoverBox);
        }
    }

    void mouseUp (const juce::MouseEvent& e) override
    {
        if (draggingCover)
        {
            draggingCover = false;
            updateCoverCursor (e.getPosition());
        }
    }

    void mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override
    {
        if (page == Page::form && formCoverPreview.isValid() && formCoverBox.contains (e.getPosition()))
        {
            const double next = juce::jlimit (formZoomSlider.getMinimum(), formZoomSlider.getMaximum(),
                                              formZoomSlider.getValue() + (double) wheel.deltaY * 0.5);
            formZoomSlider.setValue (next, juce::sendNotificationSync);
        }
    }

private:
    static void clampCoverOffset (const juce::Image& img, double zoom, double& offsetX, double& offsetY)
    {
        if (! img.isValid() || img.getWidth() <= 0 || img.getHeight() <= 0)
        {
            offsetX = 0.0;
            offsetY = 0.0;
            return;
        }
        const double z = juce::jlimit (1.0, 2.5, zoom);
        const double iw = (double) img.getWidth();
        const double ih = (double) img.getHeight();
        const double baseScale = std::max (1.0 / iw, 1.0 / ih);
        const double maxX = std::max (0.0, (iw * baseScale * z - 1.0) * 0.5);
        const double maxY = std::max (0.0, (ih * baseScale * z - 1.0) * 0.5);
        offsetX = juce::jlimit (-maxX, maxX, offsetX);
        offsetY = juce::jlimit (-maxY, maxY, offsetY);
    }

    static void drawCoverArt (juce::Graphics& g, const juce::Image& img, juce::Rectangle<int> bounds,
                              double zoom, double offsetX, double offsetY)
    {
        if (! img.isValid() || bounds.isEmpty() || img.getWidth() <= 0 || img.getHeight() <= 0)
            return;

        const double z = juce::jlimit (1.0, 2.5, zoom);
        double ox = offsetX, oy = offsetY;
        clampCoverOffset (img, z, ox, oy);

        const float bw = (float) bounds.getWidth();
        const float bh = (float) bounds.getHeight();
        const float iw = (float) img.getWidth();
        const float ih = (float) img.getHeight();
        const float baseScale = std::max (bw / iw, bh / ih);
        const float dw = iw * baseScale * (float) z;
        const float dh = ih * baseScale * (float) z;
        const float cx = bounds.toFloat().getCentreX() + (float) ox * bw;
        const float cy = bounds.toFloat().getCentreY() + (float) oy * bh;
        const auto dest = juce::Rectangle<float> (cx - dw * 0.5f, cy - dh * 0.5f, dw, dh);

        g.saveState();
        g.reduceClipRegion (bounds);
        g.setImageResamplingQuality (juce::Graphics::highResamplingQuality);
        g.drawImage (img, dest, juce::RectanglePlacement::stretchToFit, false);
        g.restoreState();
    }

    juce::Rectangle<int> formZoomBarBounds() const
    {
        return { formCoverBox.getX() + 10, formCoverBox.getBottom() - 48, formCoverBox.getWidth() - 20, 40 };
    }

    void updateCoverCursor (juce::Point<int> p)
    {
        if (page == Page::form && formCoverPreview.isValid()
            && formCoverBox.contains (p) && ! formZoomBarBounds().contains (p))
            setMouseCursor (juce::MouseCursor::PointingHandCursor);
        else
            setMouseCursor (juce::MouseCursor::NormalCursor);
    }

    static bool isProjectFile (const juce::File& f) { return f.hasFileExtension ("zip;lynx;mixx;flp;als;wav;mp3;m4a"); }

    void pickCoverArt()
    {
        coverChooser = ui::makeFileChooser ("Choose cover art", juce::File::getSpecialLocation (juce::File::userPicturesDirectory), "*.png;*.jpg;*.jpeg");
        coverChooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [this] (const juce::FileChooser& fc) {
            const auto f = fc.getResult();
            if (f.existsAsFile())
            {
                formCoverPath = f.getFullPathName();
                formCoverPreview = juce::ImageFileFormat::loadFrom (f);
                formZoomSlider.setValue (1.0, juce::dontSendNotification);
                formCoverOffsetX = 0.0;
                formCoverOffsetY = 0.0;
                repaint();
            }
        });
    }

    void openCloudOrLocal (const Entry& item)
    {
        if (item.isCloud && item.cloudId.isNotEmpty() && session.signedIn)
        {
            statusText = "Downloading \"" + item.meta.name + "\" from vibez.audio...";
            repaint();
            const auto sec = session.secret.isNotEmpty() ? session.secret : session.idToken;
            const auto cid = item.cloudId;
            const auto directUrl = item.directDownloadUrl;
            const auto cloudTitle = item.meta.name.isNotEmpty() ? item.meta.name : cid;
            const auto safeName = juce::File::createLegalFileName (cloudTitle);
            std::thread ([safe = juce::Component::SafePointer<VibezCreateExplorer> (this), sec, cid, directUrl, safeName, cloudTitle] {
                juce::File downloaded;
                juce::Result res = juce::Result::fail ("Download failed.");
                if (directUrl.startsWith ("https://"))
                {
                    int code = 0;
                    auto opts = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                                    .withConnectionTimeoutMs (30000)
                                    .withStatusCode (&code);
                    if (auto stream = juce::URL (directUrl).createInputStream (opts); stream != nullptr && code >= 200 && code < 300)
                    {
                        juce::MemoryBlock data;
                        stream->readIntoMemoryBlock (data, 256 * 1024 * 1024);
                        const auto dlDir = mixx::platform::projectsOnlineFolder();
                        dlDir.createDirectory();
                        const auto ext = directUrl.containsIgnoreCase (".flp") ? ".flp"
                                       : directUrl.containsIgnoreCase (".mixx") ? ".mixx"
                                       : ".zip";
                        downloaded = dlDir.getChildFile (safeName + ext);
                        if (downloaded.replaceWithData (data.getData(), data.getSize()))
                            res = juce::Result::ok();
                    }
                }
                if (res.failed())
                    res = vibezapi::downloadCloudProject (sec, cid, downloaded);
                juce::MessageManager::callAsync ([safe, res, downloaded, cid, cloudTitle] {
                    if (safe == nullptr) return;
                    if (res.wasOk())
                    {
                        if (safe->callbacks.onOpenCloudProject)
                            safe->callbacks.onOpenCloudProject (downloaded, cid, cloudTitle);
                        else if (safe->callbacks.onOpenProject)
                            safe->callbacks.onOpenProject (downloaded);
                    }
                    else
                    {
                        safe->statusText = res.getErrorMessage();
                        safe->repaint();
                    }
                });
            }).detach();
        }
        else if (item.file.existsAsFile() && callbacks.onOpenProject)
        {
            callbacks.onOpenProject (item.file);
        }
    }

    void showItemMenu (const Entry& item, juce::Component* target)
    {
        juce::PopupMenu m;
        if (item.isPlaylist)
        {
            m.addItem ("Open playlist", [this, dir = item.file] { activePlaylistDir = dir; currentFolder = dir; rebuildEntries(); showPage (Page::playlistDetail); });
            m.addItem ("Edit album / cover art...", [this, dir = item.file] { openForm (FormKind::editPlaylist, dir); });
            m.addItem ("Version history & rollbacks...", [this, dir = item.file, nm = item.meta.name] { openHistory (dir, nm); });
            m.addSeparator();
            m.addItem ("Reveal in Finder", [f = item.file] { f.revealToUser(); });
            m.addItem ("Delete playlist", [this, f = item.file] { f.moveToTrash(); rebuildEntries(); });
        }
        else
        {
            m.addItem (item.isCloud ? "Download & Open in mixx" : "Open in mixx", [this, item] { openCloudOrLocal (item); });
            if (! item.isCloud)
            {
                m.addItem ("Edit metadata & cover art...", [this, f = item.file] { openForm (FormKind::editTrack, f); });
                m.addItem ("Version history & rollbacks...", [this, f = item.file, nm = item.meta.name] { openHistory (f, nm); });
                juce::PopupMenu addTo;
                for (const auto& dir : rootFolder.findChildFiles (juce::File::findDirectories, false))
                {
                    if (dir.getFileName().startsWith (".") || dir.getFileName() == "Cloud Downloads") continue;
                    addTo.addItem (dir.getFileName(), [this, src = item.file, dir] {
                        src.copyFileTo (dir.getChildFile (src.getFileName()));
                        const auto mf = metaFileFor (src, false);
                        if (mf.existsAsFile()) mf.copyFileTo (dir.getChildFile (mf.getFileName()));
                        rebuildEntries();
                    });
                }
                if (addTo.getNumItems() > 0) m.addSubMenu ("Add to playlist", addTo);
                m.addItem ("Reveal in Finder", [f = item.file] { f.revealToUser(); });
                m.addSeparator();
                m.addItem ("Delete", [this, f = item.file] { f.moveToTrash(); rebuildEntries(); });
            }
        }
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (target));
    }

    struct FormContent final : public juce::Component
    {
        bool isTrack = false, showDrop = false;
        juce::String audioLabel;
        juce::Rectangle<int> dropRect;
        std::vector<std::pair<juce::String, juce::Point<int>>> labels;

        void layoutFields (int w, bool trackMode, bool postMode,
                           juce::TextButton& browseBtn, juce::TextEditor& nameEd, juce::TextEditor& slugEd,
                           juce::ComboBox& typeBox, juce::TextEditor& descEd, juce::TextEditor& tagsEd,
                           std::vector<std::unique_ptr<juce::TextButton>>& tags,
                           juce::TextEditor& bpmEd, juce::TextEditor& keyEd,
                           juce::ComboBox& visBox, juce::ComboBox& expBox,
                           juce::ToggleButton& allRights, juce::ToggleButton& ccBtn, juce::ToggleButton& freeDl,
                           const juce::String& audioText)
        {
            isTrack = trackMode;
            showDrop = postMode;
            audioLabel = audioText;
            labels.clear();
            int y = 4;
            if (showDrop)
            {
                labels.push_back ({ "Audio / Project file", { 0, y } }); y += 20;
                dropRect = { 0, y, w, 54 };
                browseBtn.setBounds (w - 88, y + 11, 78, 32);
                y += 68;
            }
            labels.push_back ({ "Name", { 0, y } }); y += 20;
            nameEd.setBounds (0, y, w, 32); y += 44;

            labels.push_back ({ "Link URL (vibez.audio/)", { 0, y } }); y += 20;
            slugEd.setBounds (0, y, w, 32); y += 44;

            if (! isTrack)
            {
                labels.push_back ({ "Release type", { 0, y } }); y += 20;
                typeBox.setBounds (0, y, w, 32); y += 44;
            }

            labels.push_back ({ "Description", { 0, y } }); y += 20;
            descEd.setBounds (0, y, w, 76); y += 88;

            labels.push_back ({ "Tags", { 0, y } }); y += 20;
            tagsEd.setBounds (0, y, w, 32); y += 40;

            int tx = 0;
            for (auto& tb : tags)
            {
                const int tw = 86;
                if (tx + tw > w) { tx = 0; y += 30; }
                tb->setBounds (tx, y, tw, 24);
                tx += tw + 6;
            }
            y += 38;

            if (isTrack)
            {
                labels.push_back ({ "BPM", { 0, y } });
                labels.push_back ({ "Key", { w / 2 + 8, y } }); y += 20;
                bpmEd.setBounds (0, y, w / 2 - 8, 32);
                keyEd.setBounds (w / 2 + 8, y, w / 2 - 8, 32); y += 44;

                labels.push_back ({ "Visibility", { 0, y } }); y += 20;
                visBox.setBounds (0, y, w, 30); y += 42;

                labels.push_back ({ "Contains explicit content", { 0, y } }); y += 20;
                expBox.setBounds (0, y, w, 30); y += 42;

                allRights.setBounds (0, y, 220, 24); y += 26;
                ccBtn.setBounds (0, y, 220, 24); y += 28;
                freeDl.setBounds (0, y, 220, 24); y += 36;
            }
            setSize (w, y + 12);
            repaint();
        }

        void paint (juce::Graphics& g) override
        {
            g.setColour (juce::Colour (0xff00c864));
            g.setFont (theme::font (12.0f, true));
            for (const auto& l : labels)
                g.drawText (l.first, l.second.x, l.second.y, 260, 16, juce::Justification::centredLeft);

            if (showDrop && ! dropRect.isEmpty())
            {
                g.setColour (juce::Colour (0xffe8f6ee));
                g.fillRect (dropRect);
                g.setColour (juce::Colour (0xff00c864));
                g.drawRect (dropRect, 1);
                g.setColour (juce::Colour (0xff1c2b22));
                g.setFont (theme::font (12.5f, true));
                g.drawFittedText (audioLabel, dropRect.reduced (12, 4).withTrimmedRight (92), juce::Justification::centredLeft, 1);
            }
        }
    };

    class GridCanvas final : public juce::Component
    {
    public:
        explicit GridCanvas (VibezCreateExplorer& o) : owner (o) {}
        void paint (juce::Graphics& g) override
        {
            if (owner.items.empty())
            {
                g.setColour (juce::Colour (0xff6a7670));
                g.setFont (theme::font (14.0f, true));
                g.drawText ("No music yet. Click Post to save/upload your mix to vibez.audio, or + Playlist to create an album.", 0, 20, getWidth(), 32, juce::Justification::centredLeft);
                return;
            }
            const int cols = 5, gap = 16;
            const int cw = std::max (120, (getWidth() - gap * (cols - 1)) / cols);
            const int ch = cw + 52;
            for (int i = 0; i < (int) owner.items.size(); ++i)
            {
                const auto& e = owner.items[(std::size_t) i];
                const int r = i / cols, c = i % cols;
                const int x = c * (cw + gap), y = r * (ch + gap);
                const auto art = juce::Rectangle<float> ((float) x, (float) y, (float) cw, (float) cw);
                if (e.cover.isValid())
                    VibezCreateExplorer::drawCoverArt (g, e.cover, { x, y, cw, cw }, e.meta.coverZoom, e.meta.coverOffsetX, e.meta.coverOffsetY);
                else if (e.isPlaylist)
                {
                    const auto hash = (std::size_t) e.meta.name.hashCode();
                    static const std::pair<juce::uint32, juce::uint32> kGrads[4] = {
                        { 0xffb3ff9e, 0xff8df5b5 }, { 0xffb9eb28, 0xff1f597d }, { 0xff25dfa1, 0xff5a1f9c }, { 0xffef2d68, 0xff408c24 }
                    };
                    g.setGradientFill (juce::ColourGradient (juce::Colour (kGrads[hash % 4].first), art.getTopLeft(),
                                                             juce::Colour (kGrads[hash % 4].second), art.getBottomRight(), false));
                    g.fillRect (art);
                }
                else
                {
                    g.setColour (juce::Colour (0xffbe00ff));
                    g.fillRect (art);
                    g.setColour (juce::Colour (0xff0a0a0e));
                    g.setFont (theme::font (std::max (24.0f, (float) cw * 0.25f), true));
                    g.drawText ("mixx", art, juce::Justification::centred);
                }
                if (e.isCloud)
                {
                    g.setColour (juce::Colour (0xd800e676));
                    g.fillRoundedRectangle (art.getX() + 6.0f, art.getY() + 6.0f, 46.0f, 16.0f, 3.0f);
                    g.setColour (juce::Colour (0xff061f11));
                    g.setFont (theme::font (9.5f, true));
                    g.drawText ("CLOUD", (int) art.getX() + 6, (int) art.getY() + 6, 46, 16, juce::Justification::centred);
                }
                if (i == hoverIndex) { g.setColour (juce::Colour (0x22000000)); g.fillRect (art); }

                g.setColour (juce::Colour (0xff111116));
                g.setFont (theme::font (13.0f, true));
                g.drawFittedText (e.meta.name, x, y + cw + 6, cw - 24, 18, juce::Justification::centredLeft, 1);
                g.setColour (juce::Colour (0xff33333d));
                g.setFont (theme::font (14.0f, true));
                g.drawText ("...", x + cw - 22, y + cw + 4, 22, 18, juce::Justification::centredRight);
                g.setColour (juce::Colour (0xff76827c));
                g.setFont (theme::font (11.0f, false));
                g.drawFittedText (juce::String::fromUTF8 (e.subtitle.toRawUTF8()), x, y + cw + 26, cw, 16, juce::Justification::centredLeft, 1);
            }
        }
        void mouseMove (const juce::MouseEvent& e) override { const int idx = hitIndex (e.getPosition()); if (idx != hoverIndex) { hoverIndex = idx; repaint(); } }
        void mouseExit (const juce::MouseEvent&) override { if (hoverIndex >= 0) { hoverIndex = -1; repaint(); } }
        void mouseDown (const juce::MouseEvent& e) override
        {
            bool onDots = false;
            const int idx = hitIndex (e.getPosition(), &onDots);
            if (idx < 0 || idx >= (int) owner.items.size()) return;
            const auto item = owner.items[(std::size_t) idx];
            if (onDots || e.mods.isPopupMenu()) { owner.showItemMenu (item, this); return; }
            if (item.isPlaylist) { owner.activePlaylistDir = item.file; owner.currentFolder = item.file; owner.rebuildEntries(); owner.showPage (Page::playlistDetail); }
            else owner.openCloudOrLocal (item);
        }
    private:
        int hitIndex (juce::Point<int> p, bool* onDots = nullptr) const
        {
            const int cols = 5, gap = 16;
            const int cw = std::max (120, (getWidth() - gap * (cols - 1)) / cols);
            const int ch = cw + 52;
            for (int i = 0; i < (int) owner.items.size(); ++i)
            {
                const int r = i / cols, c = i % cols;
                const int x = c * (cw + gap), y = r * (ch + gap);
                if (juce::Rectangle<int> (x, y, cw, ch).contains (p))
                {
                    if (onDots != nullptr) *onDots = juce::Rectangle<int> (x + cw - 28, y + cw, 28, 28).contains (p);
                    return i;
                }
            }
            return -1;
        }
        VibezCreateExplorer& owner;
        int hoverIndex = -1;
    };

    class DetailTrackList final : public juce::Component
    {
    public:
        explicit DetailTrackList (VibezCreateExplorer& o) : owner (o) {}
        void paint (juce::Graphics& g) override
        {
            if (owner.detailTracks.empty())
            {
                g.setColour (juce::Colour (0xff6a7670));
                g.setFont (theme::font (13.0f, true));
                g.drawText ("No tracks in this playlist yet. Click + Add tracks above to save your current mix here.", 0, 12, getWidth(), 28, juce::Justification::centredLeft);
                return;
            }
            const int rh = 52;
            for (int i = 0; i < (int) owner.detailTracks.size(); ++i)
            {
                const auto& t = owner.detailTracks[(std::size_t) i];
                const int y = i * rh;
                if (i == hoverRow) { g.setColour (juce::Colour (0x1400c864)); g.fillRect (0, y, getWidth(), rh - 1); }
                g.setColour (juce::Colour (0xffdfece3));
                g.drawHorizontalLine (y + rh - 1, 0.0f, (float) getWidth());

                const auto mini = juce::Rectangle<int> (8, y + 8, 36, 36);
                if (t.cover.isValid()) VibezCreateExplorer::drawCoverArt (g, t.cover, mini, t.meta.coverZoom, t.meta.coverOffsetX, t.meta.coverOffsetY);
                else { g.setColour (juce::Colour (0xffaaff9b)); g.fillRect (mini); }

                g.setColour (juce::Colour (0xff111116));
                g.setFont (theme::font (13.5f, true));
                g.drawText (t.meta.name, 54, y + 8, 260, 18, juce::Justification::centredLeft);
                g.setColour (juce::Colour (0xff687870));
                g.setFont (theme::font (11.5f, false));
                g.drawText (owner.session.username.isNotEmpty() ? owner.session.username : "you", 54, y + 26, 200, 16, juce::Justification::centredLeft);

                juce::String mid;
                if (t.meta.bpm.isNotEmpty()) mid << t.meta.bpm << "   ";
                if (t.meta.key.isNotEmpty()) mid << t.meta.key << "   ";
                if (t.meta.tags.isNotEmpty()) mid << t.meta.tags;
                g.setColour (juce::Colour (0xff5c6c63));
                g.drawFittedText (mid, 330, y + 16, getWidth() - 400, 20, juce::Justification::centredLeft, 1);

                g.setColour (juce::Colour (0xff22222c));
                g.setFont (theme::font (14.0f, true));
                g.drawText ("...", getWidth() - 36, y + 14, 28, 22, juce::Justification::centredRight);
            }
        }
        void mouseMove (const juce::MouseEvent& e) override { const int r = e.y / 52; if (r != hoverRow) { hoverRow = r; repaint(); } }
        void mouseExit (const juce::MouseEvent&) override { if (hoverRow >= 0) { hoverRow = -1; repaint(); } }
        void mouseDown (const juce::MouseEvent& e) override
        {
            const int r = e.y / 52;
            if (r < 0 || r >= (int) owner.detailTracks.size()) return;
            if (e.x >= getWidth() - 44 || e.mods.isPopupMenu())
                owner.showItemMenu (owner.detailTracks[(std::size_t) r], this);
            else
                owner.openCloudOrLocal (owner.detailTracks[(std::size_t) r]);
        }
    private:
        VibezCreateExplorer& owner;
        int hoverRow = -1;
    };

    class HistoryCanvas final : public juce::Component
    {
    public:
        explicit HistoryCanvas (VibezCreateExplorer& o) : owner (o) {}

        void paint (juce::Graphics& g) override
        {
            if (owner.historyEntries.empty())
            {
                g.setColour (juce::Colour (0xff5c6c63));
                g.setFont (theme::font (13.5f, true));
                g.drawText ("No version history yet. Add a note above and click \"Save snapshot\" or post/edit any project.", 4, 20, getWidth() - 8, 30, juce::Justification::centredLeft);
                return;
            }
            const int rh = 96;
            for (int i = 0; i < (int) owner.historyEntries.size(); ++i)
            {
                const auto& v = owner.historyEntries[(std::size_t) i];
                const int y = i * (rh + 8);
                const auto card = juce::Rectangle<float> (0.0f, (float) y, (float) getWidth(), (float) rh);
                g.setColour (i == hoverRow ? juce::Colour (0xfff1fbf4) : juce::Colour (0xfff9fefa));
                g.fillRoundedRectangle (card, 8.0f);
                g.setColour (juce::Colour (0xffc9e3d1));
                g.drawRoundedRectangle (card.reduced (0.5f), 8.0f, 1.0f);

                // Version pill
                const auto vPill = juce::Rectangle<float> (12.0f, (float) y + 12.0f, 44.0f, 22.0f);
                g.setColour (juce::Colour (0xff00e676));
                g.fillRoundedRectangle (vPill, 4.0f);
                g.setColour (juce::Colour (0xff061f11));
                g.setFont (theme::font (11.5f, true));
                g.drawText (v.id, vPill.toNearestInt(), juce::Justification::centred);

                // Action pill
                const auto aPill = juce::Rectangle<float> (62.0f, (float) y + 12.0f, 84.0f, 22.0f);
                const bool isRb = v.action.containsIgnoreCase ("Roll");
                g.setColour (isRb ? juce::Colour (0xfffff3cd) : juce::Colour (0xffe1f3e5));
                g.fillRoundedRectangle (aPill, 4.0f);
                g.setColour (isRb ? juce::Colour (0xff8a5a00) : juce::Colour (0xff155724));
                g.drawText (v.action, aPill.toNearestInt(), juce::Justification::centred);

                // Author + Target + Timestamp
                g.setColour (juce::Colour (0xff111116));
                g.setFont (theme::font (13.0f, true));
                g.drawFittedText ("@" + v.author + juce::String::fromUTF8 ("  \xc2\xb7  ") + v.targetName, 156, y + 12, getWidth() - 440, 22, juce::Justification::centredLeft, 1);

                g.setColour (juce::Colour (0xff5c6c63));
                g.setFont (theme::font (11.0f, false));
                g.drawText (v.timestamp, getWidth() - 280, y + 12, 268, 20, juce::Justification::centredRight);

                // Summary
                g.setColour (juce::Colour (0xff3c4c43));
                g.setFont (theme::font (12.0f, false));
                g.drawFittedText (v.summary, 14, y + 40, getWidth() - 280, 18, juce::Justification::centredLeft, 1);

                // Note line
                const juce::String noteLine = v.note.isNotEmpty() ? ("Note: " + v.note) : "No note yet — click Note to add one";
                g.setColour (v.note.isNotEmpty() ? juce::Colour (0xff111116) : juce::Colour (0xff809288));
                g.setFont (theme::font (12.0f, v.note.isNotEmpty()));
                g.drawFittedText (noteLine, 14, y + 62, getWidth() - 280, 22, juce::Justification::centredLeft, 1);

                // Action buttons on right: Note | Open | Rollback
                const bool hasSnap = v.snapshotPath.isNotEmpty() && juce::File (v.snapshotPath).existsAsFile();
                const auto drawMiniBtn = [&] (juce::Rectangle<float> r, juce::juce_wchar iconCp, const juce::String& lbl, bool enabled, bool accent) {
                    g.setColour (accent ? juce::Colour (0xff00e676).withAlpha (enabled ? 1.0f : 0.35f)
                                        : juce::Colour (0xffe6f4ea).withAlpha (enabled ? 1.0f : 0.45f));
                    g.fillRoundedRectangle (r, 4.0f);
                    g.setColour (juce::Colour (0xffb8d8c2));
                    g.drawRoundedRectangle (r, 4.0f, 1.0f);
                    const auto fg = juce::Colour (0xff111116).withAlpha (enabled ? 1.0f : 0.4f);
                    icons::drawGoogle (g, iconCp, { r.getX() + 6.0f, r.getY() + 5.0f, 15.0f, 15.0f }, fg);
                    g.setColour (fg);
                    g.setFont (theme::font (11.0f, true));
                    g.drawText (lbl, r.withTrimmedLeft (22.0f).toNearestInt(), juce::Justification::centredLeft);
                };
                drawMiniBtn (noteBtnRect (y), 0xe745, "Note", true, false);
                drawMiniBtn (openBtnRect (y), 0xe2c8, "Open", hasSnap, false);
                drawMiniBtn (rollbackBtnRect (y), 0xe929, "Rollback", hasSnap, true);
            }
        }

        void mouseMove (const juce::MouseEvent& e) override
        {
            const int r = e.y / 104;
            if (r != hoverRow) { hoverRow = r; repaint(); }
        }
        void mouseExit (const juce::MouseEvent&) override { if (hoverRow >= 0) { hoverRow = -1; repaint(); } }

        void mouseDown (const juce::MouseEvent& e) override
        {
            const int i = e.y / 104;
            if (i < 0 || i >= (int) owner.historyEntries.size()) return;
            const int y = i * 104;
            const auto pt = e.position;
            if (noteBtnRect (y).contains (pt))
            {
                owner.editVersionNote (i);
                return;
            }
            if (openBtnRect (y).contains (pt))
            {
                const auto f = juce::File (owner.historyEntries[(std::size_t) i].snapshotPath);
                if (f.existsAsFile() && owner.callbacks.onOpenProject)
                    owner.callbacks.onOpenProject (f);
                return;
            }
            if (rollbackBtnRect (y).contains (pt))
            {
                owner.rollbackVersion (i);
                return;
            }
        }

    private:
        juce::Rectangle<float> noteBtnRect (int y) const     { return { (float) getWidth() - 252.0f, (float) y + 56.0f, 68.0f, 26.0f }; }
        juce::Rectangle<float> openBtnRect (int y) const     { return { (float) getWidth() - 178.0f, (float) y + 56.0f, 68.0f, 26.0f }; }
        juce::Rectangle<float> rollbackBtnRect (int y) const { return { (float) getWidth() - 104.0f, (float) y + 56.0f, 92.0f, 26.0f }; }

        VibezCreateExplorer& owner;
        int hoverRow = -1;
    };

    juce::File historyLedgerFile() const
    {
        auto dir = rootFolder.getChildFile (".versions");
        dir.createDirectory();
        return dir.getChildFile ("history.json");
    }

    juce::File snapshotsFolder() const
    {
        auto dir = rootFolder.getChildFile (".versions").getChildFile ("snapshots");
        dir.createDirectory();
        return dir;
    }

    std::vector<VersionEntry> loadAllHistory() const
    {
        std::vector<VersionEntry> out;
        const auto f = historyLedgerFile();
        if (! f.existsAsFile()) return out;
        const auto v = juce::JSON::parse (f);
        if (auto* arr = v.getArray())
        {
            for (const auto& item : *arr)
            {
                VersionEntry e;
                e.id = item["id"].toString();
                e.author = item["author"].toString();
                e.action = item["action"].toString();
                e.targetName = item["targetName"].toString();
                e.summary = item["summary"].toString();
                e.note = item["note"].toString();
                e.timestamp = item["timestamp"].toString();
                e.snapshotPath = item["snapshotPath"].toString();
                e.targetPath = item["targetPath"].toString();
                out.push_back (std::move (e));
            }
        }
        return out;
    }

    void saveAllHistory (const std::vector<VersionEntry>& list) const
    {
        juce::Array<juce::var> arr;
        for (const auto& e : list)
        {
            auto* d = new juce::DynamicObject();
            d->setProperty ("id", e.id);
            d->setProperty ("author", e.author);
            d->setProperty ("action", e.action);
            d->setProperty ("targetName", e.targetName);
            d->setProperty ("summary", e.summary);
            d->setProperty ("note", e.note);
            d->setProperty ("timestamp", e.timestamp);
            d->setProperty ("snapshotPath", e.snapshotPath);
            d->setProperty ("targetPath", e.targetPath);
            arr.add (juce::var (d));
        }
        historyLedgerFile().replaceWithText (juce::JSON::toString (juce::var (arr), false));
    }

    void recordVersion (const juce::File& target, const juce::String& action, const juce::String& targetName,
                        const juce::String& summary, const juce::String& note, const juce::File& sourceFileToSnapshot)
    {
        auto all = loadAllHistory();
        const int nextNum = (int) all.size() + 1;
        VersionEntry e;
        e.id = "v" + juce::String (nextNum);
        e.author = session.username.isNotEmpty() ? session.username : juce::SystemStats::getLogonName();
        e.action = action;
        e.targetName = targetName;
        e.summary = summary;
        e.note = note;
        e.timestamp = juce::Time::getCurrentTime().formatted ("%b %d, %Y · %H:%M");
        e.targetPath = target.getFullPathName();

        if (sourceFileToSnapshot.existsAsFile())
        {
            const auto snapName = e.id + "_" + juce::String (juce::Time::currentTimeMillis()) + "_" + sourceFileToSnapshot.getFileName();
            const auto snap = snapshotsFolder().getChildFile (snapName);
            if (sourceFileToSnapshot.copyFileTo (snap))
                e.snapshotPath = snap.getFullPathName();
        }
        all.insert (all.begin(), std::move (e));
        saveAllHistory (all);
    }

    void openHistory (const juce::File& scopeTarget, const juce::String& title)
    {
        historyReturnPage = (page == Page::history) ? historyReturnPage : page;
        historyScopeTarget = scopeTarget;
        historyScopeTitle = title;
        reloadHistoryView();
        showPage (Page::history);
    }

    void reloadHistoryView()
    {
        historyEntries.clear();
        const auto all = loadAllHistory();
        const auto scopePath = historyScopeTarget.getFullPathName();
        for (const auto& e : all)
        {
            if (scopePath.isEmpty() || e.targetPath == scopePath || e.targetPath.startsWith (scopePath + juce::File::getSeparatorString()))
                historyEntries.push_back (e);
        }
        layoutScrollAreas();
        repaint();
    }

    void saveManualSnapshot()
    {
        const auto note = historyNoteEd.getText().trim();
        const auto title = historyScopeTarget.exists()
                               ? historyScopeTitle
                               : (callbacks.currentProjectName && callbacks.currentProjectName().isNotEmpty()
                                      ? callbacks.currentProjectName()
                                      : juce::String ("mixx-project"));
        const double bpm = callbacks.currentProjectBpm ? callbacks.currentProjectBpm() : 120.0;
        juce::File writtenZip;
        const auto destFolder = historyScopeTarget.isDirectory() ? historyScopeTarget : rootFolder;
        if (callbacks.onPackageCurrentProject && callbacks.onPackageCurrentProject (destFolder, title, writtenZip) && writtenZip.existsAsFile())
        {
            recordVersion (historyScopeTarget.exists() ? historyScopeTarget : writtenZip,
                           "Snapshot", title,
                           juce::String ((int) std::round (bpm)) + " BPM · Manual snapshot",
                           note, writtenZip);
            historyNoteEd.clear();
            statusText = "Saved snapshot for \"" + title + "\"";
            rebuildEntries();
            reloadHistoryView();
        }
        else if (note.isNotEmpty())
        {
            recordVersion (historyScopeTarget, "Note", title, "Project note", note, {});
            historyNoteEd.clear();
            reloadHistoryView();
        }
    }

    void editVersionNote (int visibleIndex)
    {
        if (visibleIndex < 0 || visibleIndex >= (int) historyEntries.size()) return;
        const auto targetId = historyEntries[(std::size_t) visibleIndex].id;
        const auto currentNote = historyEntries[(std::size_t) visibleIndex].note;
        auto* aw = new juce::AlertWindow ("Edit version note (" + targetId + ")", "Add or update the note for this version:", juce::MessageBoxIconType::NoIcon);
        aw->addTextEditor ("note", currentNote, "Note:");
        aw->addButton ("Save", 1, juce::KeyPress (juce::KeyPress::returnKey));
        aw->addButton ("Cancel", 0, juce::KeyPress (juce::KeyPress::escapeKey));
        aw->enterModalState (true, juce::ModalCallbackFunction::create ([this, aw, targetId] (int res) {
            if (res == 1)
            {
                const auto updated = aw->getTextEditorContents ("note").trim();
                auto all = loadAllHistory();
                for (auto& e : all)
                    if (e.id == targetId) { e.note = updated; break; }
                saveAllHistory (all);
                reloadHistoryView();
            }
            delete aw;
        }), false);
    }

    void rollbackVersion (int visibleIndex)
    {
        if (visibleIndex < 0 || visibleIndex >= (int) historyEntries.size()) return;
        const auto entry = historyEntries[(std::size_t) visibleIndex];
        const auto snap = juce::File (entry.snapshotPath);
        if (! snap.existsAsFile()) return;
        const auto dest = entry.targetPath.isNotEmpty() && ! juce::File (entry.targetPath).isDirectory()
                              ? juce::File (entry.targetPath)
                              : rootFolder.getChildFile (juce::File::createLegalFileName (entry.targetName) + ".zip");
        if (snap.copyFileTo (dest))
        {
            recordVersion (dest, "Rolled back", entry.targetName,
                           "Restored from " + entry.id + " (" + entry.timestamp + ")",
                           entry.note.isNotEmpty() ? ("Rollback note: " + entry.note) : ("Rolled back to " + entry.id),
                           dest);
            rebuildEntries();
            reloadHistoryView();
            if (callbacks.onOpenProject)
                callbacks.onOpenProject (dest);
        }
    }

    void layoutScrollAreas()
    {
        if (gridCanvas != nullptr)
        {
            const int vw = std::max (400, gridViewport.getWidth() - 12);
            const int cols = 5, gap = 16;
            const int cw = std::max (120, (vw - gap * (cols - 1)) / cols);
            const int ch = cw + 52;
            const int rows = std::max (1, ((int) items.size() + cols - 1) / cols);
            gridCanvas->setSize (vw, std::max (gridViewport.getHeight(), rows * (ch + gap) + 16));
            gridCanvas->repaint();
        }
        if (detailCanvas != nullptr)
        {
            const int vw = std::max (400, detailViewport.getWidth() - 12);
            detailCanvas->setSize (vw, std::max (detailViewport.getHeight(), (int) detailTracks.size() * 52 + 16));
            detailCanvas->repaint();
        }
        if (historyCanvas != nullptr)
        {
            const int vw = std::max (400, historyViewport.getWidth() - 12);
            historyCanvas->setSize (vw, std::max (historyViewport.getHeight(), (int) historyEntries.size() * 104 + 20));
            historyCanvas->repaint();
        }
    }

    Callbacks callbacks;
    vibezapi::Session session;
    juce::String statusText;
    juce::File rootFolder, currentFolder, activePlaylistDir, formTarget, formPickedAudio;
    Page page = Page::grid, historyReturnPage = Page::grid;
    FormKind formKind = FormKind::postTrack;
    bool sortByName = false;
    std::vector<Entry> items, cloudItems, detailTracks;
    juce::File historyScopeTarget;
    juce::String historyScopeTitle = "All Create Activity";
    std::vector<VersionEntry> historyEntries;

    juce::TextButton postBtn, playlistBtn, historyBtn, analyticsBtn, sortBtn, refreshBtn;
    juce::TextButton historyBackBtn, historySnapBtn;
    juce::TextEditor historyNoteEd;
    juce::TextButton backToPlaylistsBtn, detailChangeCoverBtn, detailShareBtn, detailEditBtn, detailInsightsBtn, detailAddTracksBtn;
    juce::TextButton formDeleteBtn, formSaveBtn, formCancelBtn, formCoverBtn, formZoomResetBtn, formBrowseAudioBtn;
    juce::Slider formZoomSlider;
    juce::ComboBox formTypeBox, formVisBox, formExplicitBox;
    juce::ToggleButton formAllRightsBtn, formCCBtn, formFreeDlBtn;
    juce::TextEditor formNameEd, formSlugEd, formDescEd, formTagsEd, formBpmEd, formKeyEd;
    std::vector<std::unique_ptr<juce::TextButton>> tagButtons;
    juce::Rectangle<int> formCoverBox;
    juce::String formCoverPath;
    juce::Image formCoverPreview;
    double formCoverOffsetX = 0.0, formCoverOffsetY = 0.0;
    bool draggingCover = false;
    juce::Point<float> coverDragStartPos;
    double coverDragStartOffsetX = 0.0, coverDragStartOffsetY = 0.0;
    std::unique_ptr<juce::FileChooser> coverChooser, audioChooser;
    FormContent formContent;
    juce::Viewport gridViewport, detailViewport, formViewport, historyViewport;
    std::unique_ptr<GridCanvas> gridCanvas;
    std::unique_ptr<DetailTrackList> detailCanvas;
    std::unique_ptr<HistoryCanvas> historyCanvas;
};

#if MIXX_HAS_MODERN_WEBVIEW
class VibezCreateWebPanel final : public juce::Component
{
public:
    explicit VibezCreateWebPanel (VibezCreateExplorer::Callbacks cb)
        : callbacks (std::move (cb))
    {
        auto styleBarBtn = [] (juce::TextButton& b) {
            b.setColour (juce::TextButton::buttonColourId, juce::Colour (0xffeef7f1));
            b.setColour (juce::TextButton::textColourOffId, juce::Colour (0xff15151a));
        };
        auto styleAccentBtn = [] (juce::TextButton& b) {
            b.setColour (juce::TextButton::buttonColourId, juce::Colour (0xff00e676));
            b.setColour (juce::TextButton::textColourOffId, juce::Colour (0xff061f11));
        };

        backBtn.setButtonText (juce::String::fromUTF8 ("\xe2\x86\x90"));
        fwdBtn.setButtonText (juce::String::fromUTF8 ("\xe2\x86\x92"));
        reloadBtn.setButtonText (juce::String::fromUTF8 ("\xe2\x86\xbb"));
        createBtn.setButtonText ("Create");
        exportZipBtn.setButtonText ("Attach WAV + Stems");
        openBrowserBtn.setButtonText ("Browser");

        for (auto* b : { &backBtn, &fwdBtn, &reloadBtn, &createBtn, &openBrowserBtn })
            styleBarBtn (*b);
        styleAccentBtn (exportZipBtn);

        backBtn.onClick = [this] { if (web != nullptr) web->goBack(); };
        fwdBtn.onClick = [this] { if (web != nullptr) web->goForward(); };
        reloadBtn.onClick = [this] { if (web != nullptr) web->refresh(); };
        createBtn.onClick = [this] {
            if (web != nullptr)
                web->evaluateJavascript ("(function(){ var b=document.querySelector('button[data-tab=\"New\"]'); if(b) b.click(); else window.location.href='https://vibez.audio/create'; })();");
        };
        openBrowserBtn.onClick = [this] {
            juce::URL (currentUrl.isNotEmpty() ? currentUrl : vibezapi::apiUrl ("/create")).launchInDefaultBrowser();
        };
        exportZipBtn.onClick = [this] { attachCurrentProjectWavAndStems(); };

        // Top navigation bar removed: webview fills 100% of the window and stays on vibez Create
        for (auto* b : { &backBtn, &fwdBtn, &reloadBtn, &createBtn, &exportZipBtn, &openBrowserBtn })
            b->setVisible (false);

        auto buildEmbedUserScript = [] () -> juce::String {
            const auto sess = vibezapi::loadSession();
            const auto apiBaseJson = juce::JSON::toString (juce::var (vibezapi::apiBaseUrl()), false);
            const auto createUrlJson = juce::JSON::toString (juce::var (vibezapi::apiUrl ("/create")), false);
            const auto authHdr = vibezapi::bearerToken (sess);
            const auto authHdrJson = juce::JSON::toString (juce::var (authHdr), false);

            return vibezapi::buildWebAuthSyncScript (sess) + R"JS(
(function() {
  const mixxApiBase = )JS" + apiBaseJson + R"JS(;
  const mixxCreateUrl = )JS" + createUrlJson + R"JS(;
  const mixxBearerToken = )JS" + authHdrJson + R"JS(;
  // 1. Hide site header, audio progress bar, desktop/mobile media players, and tabbars — show ONLY Create (#screen)
  const css = `
    html body #app-header,
    html body[data-page="desktop-app"] #app-header,
    html body[data-phone-app] #app-header,
    html body #audio-progress-bar,
    html body #desktop-player,
    html body #mobile-mini-player,
    html body #mobile-tabbar,
    html body .mobile-tabbar {
      display: none !important;
    }
    html, body {
      margin: 0 !important;
      padding: 0 !important;
      overflow: hidden !important;
      height: 100% !important;
    }
    main.workbench, section.device {
      display: block !important;
      grid-template-columns: 1fr !important;
      grid-template-rows: 1fr !important;
      width: 100vw !important;
      max-width: 100vw !important;
      height: 100vh !important;
      min-height: 100vh !important;
      margin: 0 !important;
      padding: 0 !important;
      border: 0 !important;
      box-shadow: none !important;
    }
    #screen {
      grid-column: 1 / -1 !important;
      grid-row: 1 / -1 !important;
      width: 100% !important;
      max-width: 100% !important;
      height: 100vh !important;
      margin: 0 !important;
      padding: 14px 18px 28px 18px !important;
      box-sizing: border-box !important;
      overflow-y: auto !important;
    }
    .create-card-grid {
      grid-template-columns: repeat(auto-fill, minmax(124px, 1fr)) !important;
      gap: 12px !important;
    }
    .create-card, .track-row, .album-card, .post-uploads, .new-creation-page {
      -webkit-user-select: none !important;
      user-select: none !important;
    }
    input, textarea, [contenteditable] {
      -webkit-user-select: text !important;
      user-select: text !important;
    }
    .create-card-head strong {
      font-size: 12px !important;
      line-height: 1.25 !important;
    }
    .create-card-meta, .create-card-saved {
      font-size: 10.5px !important;
    }
    .new-creation-page h1, .new-creation-page h2 {
      font-size: 20px !important;
    }
    .post-uploads .section-heading h3 {
      font-size: 15px !important;
    }
    #track-options-sheet [data-download-track],
    .version-history-page article a.pill[href] {
      display: none !important;
    }
  `;
  function injectStyle() {
    const existing = document.getElementById('__mixx-embed-css');
    if (existing) {
      if (document.head && existing.parentNode === document.head && document.head.lastElementChild !== existing)
        document.head.appendChild(existing);
      return;
    }
    const s = document.createElement('style');
    s.id = '__mixx-embed-css';
    s.textContent = css;
    (document.head || document.documentElement).appendChild(s);
  }
  injectStyle();
  document.addEventListener('DOMContentLoaded', injectStyle);

  // 2. Keep embedded view focused on Create (never settle for Home or Profile!)
  let landedOnCreate = false;
  let ensureTries = 0;
  let lastEnsureClick = 0;
  function ensureCreateTab() {
    try {
      if (landedOnCreate) return;
      ensureTries++;
      if (document.querySelector('.new-creation-page, .edit-track-page, .edit-playlist-page, .version-history-page, .create-card-grid, .post-uploads')) {
        landedOnCreate = true;
        return;
      }
      const now = Date.now();
      if (now - lastEnsureClick < 650) return;
      const btn = document.querySelector('button[data-tab="New"]');
      if (btn) {
        lastEnsureClick = now;
        btn.click();
        return;
      }
      const p = window.location.pathname || '/';
      if (p !== '/create' && !p.startsWith('/create')) {
        lastEnsureClick = now;
        window.location.replace(mixxCreateUrl);
      }
    } catch (_) {}
  }

  window.addEventListener('DOMContentLoaded', injectStyle);
  window.addEventListener('load', function() {
    injectStyle();
    ensureCreateTab();
    const timer = setInterval(function() {
      ensureCreateTab();
      if (landedOnCreate || ensureTries > 40) clearInterval(timer);
    }, 200);
  });
  // 4. Frosted loading overlay for rendering WAV, packaging stems, and uploading/saving
  window.__mixxLoading = {
    nativeActive: false,
    ensureEl() {
      let el = document.getElementById('__mixx-loading-overlay');
      if (el) return el;
      const st = document.createElement('style');
      st.id = '__mixx-loading-style';
      st.textContent = `
        #__mixx-loading-overlay {
          position: fixed; inset: 0; z-index: 999999;
          background: rgba(235, 252, 241, 0.82);
          backdrop-filter: blur(8px); -webkit-backdrop-filter: blur(8px);
          display: none; pointer-events: none; align-items: center; justify-content: center;
          font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif;
        }
        #__mixx-loading-overlay.is-open {
          display: flex; pointer-events: auto;
        }
        #__mixx-stems-pill {
          position: fixed; right: 16px; bottom: 16px; z-index: 999990;
          background: #111614; color: #eafff4; border: 1px solid #00ff96;
          padding: 8px 14px; font-size: 12px; font-weight: 600;
          display: none; align-items: center; gap: 8px; pointer-events: none;
          box-shadow: 0 8px 24px rgba(0, 0, 0, 0.25);
          font-family: Arial, -apple-system, BlinkMacSystemFont, sans-serif;
        }
        #__mixx-stems-pill .__mixx-dot {
          width: 8px; height: 8px; border-radius: 50%; background: #00ff96;
          animation: __mixxPulse 1.1s ease-in-out infinite;
        }
        @keyframes __mixxPulse { 0%,100% { opacity: 0.35; } 50% { opacity: 1; } }
        #__mixx-loading-card {
          background: #ffffff; border: 1px solid rgba(0, 200, 100, 0.28);
          border-radius: 16px; padding: 28px 34px; min-width: 320px; max-width: 420px;
          box-shadow: 0 16px 48px rgba(10, 35, 22, 0.14);
          display: flex; flex-direction: column; align-items: center; gap: 12px; text-align: center;
        }
        #__mixx-loading-spin {
          width: 36px; height: 36px; border-radius: 50%;
          border: 3.5px solid rgba(0, 230, 118, 0.22);
          border-top-color: #00e676; border-right-color: #a855f7;
          animation: __mixxSpin 0.85s linear infinite;
        }
        @keyframes __mixxSpin { to { transform: rotate(360deg); } }
        #__mixx-loading-title { font-size: 16px; font-weight: 700; color: #111614; margin: 0; }
        #__mixx-loading-sub { font-size: 12.5px; color: #4b6156; margin: 0; }
        #__mixx-loading-bar-wrap {
          width: 100%; height: 7px; border-radius: 999px;
          background: rgba(0, 200, 100, 0.14); overflow: hidden; margin-top: 4px;
        }
        #__mixx-loading-bar {
          height: 100%; width: 35%; border-radius: 999px;
          background: linear-gradient(90deg, #00e676, #a855f7);
          transition: width 0.18s ease;
        }
        #__mixx-loading-bar.indeterminate {
          width: 42% !important;
          animation: __mixxSlide 1.15s ease-in-out infinite;
        }
        @keyframes __mixxSlide {
          0% { transform: translateX(-110%); }
          100% { transform: translateX(260%); }
        }
      `;
      (document.head || document.documentElement).appendChild(st);
      el = document.createElement('div');
      el.id = '__mixx-loading-overlay';
      el.innerHTML = '<div id="__mixx-loading-card"><div id="__mixx-loading-spin"></div><div id="__mixx-loading-title">Uploading...</div><div id="__mixx-loading-sub">Please wait</div><div id="__mixx-loading-bar-wrap"><div id="__mixx-loading-bar" class="indeterminate"></div></div></div>';
      (document.body || document.documentElement).appendChild(el);
      return el;
    },
    show(title, sub, progress, isNative) {
      if (isNative) this.nativeActive = true;
      const el = this.ensureEl();
      if (!el.classList.contains('is-open')) el.classList.add('is-open');
      if (el.style.display !== 'flex') el.style.display = 'flex';
      if (el.style.pointerEvents !== 'auto') el.style.pointerEvents = 'auto';
      const t = document.getElementById('__mixx-loading-title');
      const s = document.getElementById('__mixx-loading-sub');
      const b = document.getElementById('__mixx-loading-bar');
      if (t && title && t.textContent !== title) t.textContent = title;
      if (s && sub !== undefined && s.textContent !== sub) s.textContent = sub;
      if (b) {
        if (typeof progress === 'number' && progress >= 0) {
          if (b.classList.contains('indeterminate')) b.classList.remove('indeterminate');
          const nextW = Math.max(4, Math.min(100, Math.round(progress * 100))) + '%';
          if (b.style.width !== nextW) b.style.width = nextW;
        } else {
          if (!b.classList.contains('indeterminate')) b.classList.add('indeterminate');
        }
      }
    },
    hide(isNative) {
      if (isNative) this.nativeActive = false;
      if (this.nativeActive) return;
      const el = document.getElementById('__mixx-loading-overlay');
      if (el) {
        if (el.classList.contains('is-open')) el.classList.remove('is-open');
        if (el.style.display !== 'none') el.style.display = 'none';
        if (el.style.pointerEvents !== 'none') el.style.pointerEvents = 'none';
      }
      if (isNative) {
        try { window.focus(); } catch (_) {}
      }
    },
    setStemsStatus(text, active) {
      let pill = document.getElementById('__mixx-stems-pill');
      if (!pill) {
        this.ensureEl();
        pill = document.createElement('div');
        pill.id = '__mixx-stems-pill';
        pill.innerHTML = '<span class="__mixx-dot"></span><span id="__mixx-stems-pill-txt"></span>';
        (document.body || document.documentElement).appendChild(pill);
      }
      const txt = document.getElementById('__mixx-stems-pill-txt');
      if (txt && text && txt.textContent !== text) txt.textContent = text;
      const nextDisp = active ? 'flex' : 'none';
      if (pill.style.display !== nextDisp) pill.style.display = nextDisp;
      const statusEl = document.getElementById('stems-upload-status');
      if (statusEl && text && active && statusEl.textContent !== text) statusEl.textContent = text;
    }
  };

  function syncWebUploadOverlay() {
    if (window.__mixxLoading.nativeActive || authOverlayActive) return;
    const saveBtns = document.querySelectorAll('button[disabled]');
    for (const b of saveBtns) {
      const txt = (b.textContent || '').trim();
      if (/^(saving|uploading|publishing)/i.test(txt)) {
        window.__mixxLoading.show('Uploading track to vibez...', txt + ' Please keep this window open.', -1, false);
        return;
      }
    }
    window.__mixxLoading.hide(false);
  }

  // 5. Fast file injector + native pre-uploaded stems bridge + Open in mixx button
  window.__mixxPreuploadedStems = window.__mixxPreuploadedStems || {};
  window.__mixxPlaylistTrackMeta = window.__mixxPlaylistTrackMeta || {};
  window.__mixxSavedPlaylistTracks = window.__mixxSavedPlaylistTracks || {};
  function patchStemsUploader() {}
  window.__mixxSetPlaylistTrackMeta = function(title, bpm, musicalKey) {
    try {
      const k = String(title || '').trim().toLowerCase();
      if (!k) return;
      const cur = window.__mixxPlaylistTrackMeta[k] || {};
      if (bpm && Number(bpm) > 10) cur.bpm = Math.round(Number(bpm));
      if (musicalKey && String(musicalKey).trim()) cur.musical_key = String(musicalKey).trim();
      window.__mixxPlaylistTrackMeta[k] = cur;
    } catch (_) {}
  };
  window.__mixxAttachPlaylistStems = async function(title, stemsUrl, stemsName) {
    try {
      const k = String(title || '').trim().toLowerCase();
      if (!k || !stemsUrl) return false;
      const cur = window.__mixxPlaylistTrackMeta[k] || {};
      cur.stems_url = String(stemsUrl);
      cur.stems_name = String(stemsName || '');
      window.__mixxPlaylistTrackMeta[k] = cur;
      return true;
    } catch (e) { console.error('mixx playlist stems attach error', e); return false; }
  };
  window.__mixxAttachPreuploadedStems = function(fileName, downloadUrl) {
    try {
      patchStemsUploader();
      window.__mixxPreuploadedStems[fileName] = downloadUrl;
      const input = document.getElementById('upload-stems-file') || document.getElementById('upload-pl-stems-file');
      if (!input) return false;
      const stub = new File([' '], fileName, { type: 'application/zip' });
      const dt = new DataTransfer();
      dt.items.add(stub);
      input.files = dt.files;
      input.dispatchEvent(new Event('change', { bubbles: true }));
      return true;
    } catch (e) { console.error('mixx stems attach error', e); return false; }
  };

  window.__mixxInject = {
    chunks: {},
    start(key) { this.chunks[key] = []; },
    push(key, b64) { if (this.chunks[key]) this.chunks[key].push(b64); },
    async finish(key, inputIds, fileName, mimeType) {
      try {
        const list = this.chunks[key] || [];
        delete this.chunks[key];
        const parts = [];
        for (const b64 of list) {
          try {
            const resp = await fetch('data:' + mimeType + ';base64,' + b64);
            parts.push(await resp.blob());
          } catch (_) {
            const bin = atob(b64);
            const arr = new Uint8Array(bin.length);
            for (let i = 0; i < bin.length; i++) arr[i] = bin.charCodeAt(i);
            parts.push(arr);
          }
        }
        const file = new File(parts, fileName, { type: mimeType });
        for (const id of inputIds) {
          const input = document.getElementById(id);
          if (!input) continue;
          const dt = new DataTransfer();
          dt.items.add(file);
          input.files = dt.files;
          input.dispatchEvent(new Event('change', { bubbles: true }));
          return true;
        }
      } catch (e) { console.error('mixx file inject error', e); }
      return false;
    }
  };

  function extractAudioUrl(tr) {
    if (!tr) return '';
    const u = tr.preview_url || tr.audio_url || tr.audio || tr.wav_url || tr.mp3_url || tr.file_url || '';
    return (typeof u === 'string' && /^https?:\/\//i.test(u)) ? u : '';
  }
  function extractStemsUrl(tr) {
    if (!tr) return '';
    const u = tr.stems_url || tr.project_url || tr.mixx_url || '';
    return (typeof u === 'string' && /^https?:\/\//i.test(u)) ? u : '';
  }
  function formatDropTrackName(artist, title, bpm, key) {
    const cleanArtist = String(artist || '').trim().replace(/^@+/, '').trim();
    const cleanTitle = String(title || '').trim();
    let base = (cleanArtist && cleanTitle && !cleanTitle.toLowerCase().startsWith(cleanArtist.toLowerCase() + ' - '))
      ? (cleanArtist + ' - ' + cleanTitle)
      : (cleanTitle || cleanArtist || 'vibez-track');
    const lowerBase = base.toLowerCase();
    const numBpm = Number(bpm);
    if (Number.isFinite(numBpm) && numBpm > 10 && numBpm <= 400) {
      const bpmTag = Math.round(numBpm) + 'bpm';
      if (!lowerBase.includes(bpmTag) && !lowerBase.includes(Math.round(numBpm) + ' bpm')) {
        base += ' ' + bpmTag;
      }
    }
    const cleanKey = String(key || '').trim();
    const lowerKey = cleanKey.toLowerCase();
    if (cleanKey && lowerKey !== 'unknown' && lowerKey !== 'unknown key' && lowerKey !== 'none' && lowerKey !== 'n/a') {
      if (!base.toLowerCase().includes(lowerKey)) {
        base += ' ' + cleanKey;
      }
    }
    return base;
  }
  async function fetchTrackBySlug(slug) {
    if (!slug) return null;
    if (window.__mixxTrackCache && window.__mixxTrackCache[slug] && (window.__mixxTrackCache[slug].audioUrl || window.__mixxTrackCache[slug].stemsUrl)) {
      return window.__mixxTrackCache[slug];
    }
    const slugStr = String(slug);
    let tr = null;

    // 1. Live Firestore SDK (if loaded & initialized in the page)
    try {
      if (window.firebase && typeof window.firebase.firestore === 'function') {
        const fs = window.firebase.firestore();
        const qSnap = await fs.collection('tracks').where('slug', '==', slugStr).limit(1).get();
        if (qSnap && !qSnap.empty && qSnap.docs[0]) {
          tr = qSnap.docs[0].data() || null;
        } else {
          const dSnap = await fs.collection('tracks').doc(slugStr).get();
          if (dSnap && dSnap.exists) tr = dSnap.data() || null;
        }
      }
    } catch (_) {}

    // 2. Fallback: Firestore REST runQuery on tracks where slug == slugStr
    if (!tr) {
      const qUrl = 'https://firestore.googleapis.com/v1/projects/vibez-73/databases/(default)/documents:runQuery';
      const body = JSON.stringify({
        structuredQuery: {
          from: [{ collectionId: 'tracks' }],
          where: {
            fieldFilter: {
              field: { fieldPath: 'slug' },
              op: 'EQUAL',
              value: { stringValue: slugStr }
            }
          },
          limit: 1
        }
      });
      const runFsQuery = async (withAuth) => {
        const headers = { 'Content-Type': 'application/json' };
        if (withAuth && mixxBearerToken) headers['Authorization'] = 'Bearer ' + mixxBearerToken;
        return fetch(qUrl, { method: 'POST', headers, body });
      };
      try {
        let resp = await runFsQuery(Boolean(mixxBearerToken));
        if ((resp.status === 401 || resp.status === 403) && mixxBearerToken) {
          resp = await runFsQuery(false);
        }
        if (resp.ok) {
          const rows = await resp.json();
          const fields = (Array.isArray(rows) && rows.length && rows[0].document && rows[0].document.fields)
                           ? rows[0].document.fields : null;
          if (fields) {
            const unwrapVal = (v) => {
              if (!v || typeof v !== 'object') return undefined;
              if ('stringValue' in v) return v.stringValue;
              if ('integerValue' in v) return Number(v.integerValue);
              if ('doubleValue' in v) return Number(v.doubleValue);
              if ('booleanValue' in v) return Boolean(v.booleanValue);
              if ('nullValue' in v) return null;
              return undefined;
            };
            tr = {};
            for (const [k, v] of Object.entries(fields)) {
              const uv = unwrapVal(v);
              if (uv !== undefined) tr[k] = uv;
            }
          }
        }
      } catch (_) {}
    }

    if (!tr) return null;
    const rawArtist = tr.artist_name || tr.artist || tr.artist_handle || tr.handle || '';
    const rawTitle = tr.title || slugStr;
    const formatted = formatDropTrackName(rawArtist, rawTitle, tr.bpm, tr.musical_key || tr.key);
    const info = {
      slug: slugStr,
      title: String(formatted),
      audioUrl: extractAudioUrl(tr),
      stemsUrl: extractStemsUrl(tr),
      stemsName: String(tr.stems_name || '')
    };
    window.__mixxTrackCache = window.__mixxTrackCache || {};
    window.__mixxTrackCache[slug] = info;
    return info;
  }

  // Inject "Open in mixx" buttons into the vibez track options sheet (for .mp3, .wav, .zip/.mixx)
  function injectOpenInMixxButtons() {
    try {
      const sheet = document.getElementById('track-options-sheet');
      if (!sheet || !sheet.open) return;
      const list = sheet.querySelector('.sheet-body > div:last-child');
      if (!list || list.dataset.mixxOpenInjected === '1') return;

      const slugBtn = list.querySelector('[data-copy-link], [data-edit-track], [data-queue-next], [data-download-track]');
      const slug = slugBtn ? (slugBtn.getAttribute('data-copy-link') || slugBtn.getAttribute('data-edit-track') || slugBtn.getAttribute('data-queue-next') || slugBtn.getAttribute('data-download-track') || '') : '';
      if (!slug) return;

      list.dataset.mixxOpenInjected = '1';
      const titleText = (sheet.querySelector('.sheet-header h3')?.textContent || slug).trim();

      const makeRowBtn = (label, iconName, onClick) => {
        const btn = document.createElement('button');
        btn.type = 'button';
        btn.className = 'settings-row';
        btn.style.cssText = 'color:#00a859;font-weight:700;';
        btn.innerHTML = '<span class="material-symbols-outlined" aria-hidden="true">' + iconName + '</span><span>' + label + '</span>';
        btn.addEventListener('click', (ev) => {
          ev.preventDefault();
          ev.stopPropagation();
          try { sheet.close(); } catch (_) {}
          onClick();
        });
        return btn;
      };

      const openTrackMedia = async (preferStems) => {
        if (window.__mixxLoading) {
          window.__mixxLoading.show('Opening in mixx...', titleText, -1, true);
        }
        try {
          const info = await fetchTrackBySlug(slug);
          const stemsUrl = info ? info.stemsUrl : '';
          const stemsName = info ? info.stemsName : '';
          const audioUrl = info ? info.audioUrl : '';
          const url = preferStems ? (stemsUrl || audioUrl) : (audioUrl || stemsUrl);
          const isProject = Boolean(url && url === stemsUrl && stemsUrl);
          if (!url) {
            if (window.__mixxLoading) window.__mixxLoading.hide(true);
            return;
          }
          if (window.__JUCE__ && window.__JUCE__.backend && window.__JUCE__.backend.emitEvent) {
            window.__JUCE__.backend.emitEvent('mixxOpenMedia', {
              url: String(url),
              fileName: String(isProject ? (stemsName || (titleText + '.zip')) : ''),
              isProject: isProject,
              slug: String(slug),
              title: String(info && info.title ? info.title : titleText)
            });
          }
        } catch (err) {
          console.error('mixx open failed', err);
          if (window.__mixxLoading) window.__mixxLoading.hide(true);
        }
      };

      // Insert immediate "Open in mixx" button, then refine if both project (.zip) and audio (.mp3/.wav) exist
      const primaryBtn = makeRowBtn('Open in mixx', 'open_in_new', () => openTrackMedia(true));
      list.insertBefore(primaryBtn, list.firstChild);

      fetchTrackBySlug(slug).then((info) => {
        if (!info || !primaryBtn.isConnected) return;
        const hasStems = Boolean(info.stemsUrl);
        const hasAudio = Boolean(info.audioUrl);
        if (hasStems && hasAudio) {
          primaryBtn.querySelector('span:last-child').textContent = 'Open project (.zip / mixx) in mixx';
          const audioBtn = makeRowBtn('Open audio (.mp3 / .wav) in mixx', 'audio_file', () => openTrackMedia(false));
          primaryBtn.insertAdjacentElement('afterend', audioBtn);
        } else if (hasStems) {
          primaryBtn.querySelector('span:last-child').textContent = 'Open project in mixx';
        } else if (hasAudio) {
          primaryBtn.querySelector('span:last-child').textContent = 'Open in mixx';
        }
      }).catch(() => {});
    } catch (_) {}
  }

  function injectPlaylistMixxUpload() {
    try {
      const uploadBtn = document.getElementById('pl-add-upload-btn');
      const uploadInput = document.getElementById('pl-add-upload-input');
      if (!uploadBtn || !uploadInput || uploadBtn.dataset.mixxPlPatched === '1') return;
      uploadBtn.dataset.mixxPlPatched = '1';
      uploadBtn.title = 'Render & upload current mixx track into this playlist';
      uploadBtn.innerHTML = '<span class="material-symbols-outlined" aria-hidden="true">upload</span> Upload mixx';
      if (!document.getElementById('pl-add-browse-btn')) {
        const browseBtn = document.createElement('button');
        browseBtn.type = 'button';
        browseBtn.id = 'pl-add-browse-btn';
        browseBtn.className = 'pill';
        browseBtn.style.cssText = 'flex:none;white-space:nowrap;';
        browseBtn.title = 'Choose audio file(s) from your computer';
        browseBtn.innerHTML = '<span class="material-symbols-outlined" aria-hidden="true">folder_open</span> Browse';
        browseBtn.addEventListener('click', (ev) => {
          ev.preventDefault();
          ev.stopPropagation();
          uploadInput.click();
        });
        uploadBtn.insertAdjacentElement('afterend', browseBtn);
      }
    } catch (_) {}
  }

  function checkAutoAttachUploadForm() {
    try {
      patchStemsUploader();
      const audioIn = document.getElementById('upload-audio-file');
      const stemsIn = document.getElementById('upload-stems-file');
      if (!audioIn || !stemsIn || audioIn.dataset.mixxAutoTriggered === '1') return;
      const dropText = (document.getElementById('upload-audio-drop')?.textContent || '').toLowerCase();
      const stemsText = (document.getElementById('stems-upload-status')?.textContent || '').toLowerCase();
      if (dropText.includes('choose or drop') && stemsText.includes('no stem archive')) {
        audioIn.dataset.mixxAutoTriggered = '1';
        if (window.__mixxLoading) {
          window.__mixxLoading.show('Preparing your mixx track...', 'Rendering MP3 from mixx', 0.04, true);
        }
        if (window.__JUCE__ && window.__JUCE__.backend && window.__JUCE__.backend.emitEvent) {
          window.__JUCE__.backend.emitEvent('mixxAutoAttach', {});
        }
      }
    } catch (_) {}
  }
  function openVersionHistoryForSlug(slug) {
    if (!slug) return;
    try {
      const b = document.createElement('button');
      b.type = 'button';
      b.dataset.versionHistory = String(slug);
      b.style.display = 'none';
      document.body.appendChild(b);
      b.click();
      b.remove();
    } catch (_) {}
  }

  function injectVersionHistoryMixxButtons() {
    try {
      const page = document.querySelector('.version-history-page');
      if (!page || page.dataset.mixxVhInjected === '1') return;
      const playBtn = page.querySelector('[data-play]');
      const slug = playBtn ? (playBtn.getAttribute('data-play') || '') : '';
      if (!slug) return;
      page.dataset.mixxVhInjected = '1';

      const emitOpen = (url, fileName, isProject, titleText) => {
        if (!url) return;
        if (window.__mixxLoading) {
          window.__mixxLoading.show('Opening in mixx...', titleText || slug, -1, true);
        }
        if (window.__JUCE__ && window.__JUCE__.backend && window.__JUCE__.backend.emitEvent) {
          window.__JUCE__.backend.emitEvent('mixxOpenMedia', {
            url: String(url),
            fileName: String(fileName || ''),
            isProject: Boolean(isProject),
            slug: String(slug),
            title: String(titleText || slug)
          });
        }
      };

      const makePill = (label, iconName, isPrimary, onClick) => {
        const btn = document.createElement('button');
        btn.type = 'button';
        btn.className = isPrimary ? 'pill primary' : 'pill';
        btn.innerHTML = '<span class="material-symbols-outlined" aria-hidden="true">' + iconName + '</span> ' + label;
        btn.addEventListener('click', (ev) => {
          ev.preventDefault();
          ev.stopPropagation();
          onClick();
        });
        return btn;
      };

      fetchTrackBySlug(slug).then((info) => {
        if (!page.isConnected) return;
        const articles = page.querySelectorAll('article');
        articles.forEach((art, idx) => {
          const dlLink = art.querySelector('a.pill[href]');
          const actionRow = dlLink ? dlLink.parentElement : null;
          if (!actionRow || actionRow.dataset.mixxActionsAdded === '1') return;
          actionRow.dataset.mixxActionsAdded = '1';

          const rawHref = dlLink ? (dlLink.getAttribute('href') || '') : '';
          const versionAudioUrl = /^https?:\/\//i.test(rawHref) ? rawHref : (info ? info.audioUrl : '');
          const stemsUrl = info ? info.stemsUrl : '';
          const stemsName = info ? info.stemsName : '';
          const formattedTitle = info && info.title ? info.title : slug;

          if (stemsUrl && idx === 0) {
            const stemsBtn = makePill('Open stems in mixx', 'folder_zip', true, () => {
              emitOpen(stemsUrl, stemsName || (formattedTitle + '.zip'), true, formattedTitle);
            });
            actionRow.insertBefore(stemsBtn, actionRow.firstChild);
          }
          if (versionAudioUrl) {
            const audioBtn = makePill(stemsUrl && idx === 0 ? 'Open audio in mixx' : 'Open in mixx', 'open_in_new', !(stemsUrl && idx === 0), () => {
              emitOpen(versionAudioUrl, '', false, formattedTitle);
            });
            if (stemsUrl && idx === 0 && actionRow.firstChild)
              actionRow.firstChild.insertAdjacentElement('afterend', audioBtn);
            else
              actionRow.insertBefore(audioBtn, actionRow.firstChild);
          }
        });
      }).catch(() => {});
    } catch (_) {}
  }

  // Drag tracks from Create / Playlist straight into mixx Playlist
  window.__mixxTrackCache = window.__mixxTrackCache || {};
  let dragCandidate = null;
  let dragActive = false;
  let suppressNextClickUntil = 0;

  function findDraggableTrackEl(target) {
    if (!target || !target.closest) return null;
    if (target.closest('.version-history-page, .row-drag-handle, .row-more, .row-like, .row-select-btn, .create-card-select, [data-track-options], [data-playlist-options], [data-open-playlist], input, textarea, select, dialog')) return null;
    const row = target.closest('.track-row, .album-card[data-play], .create-card[data-drag-track]');
    if (!row) return null;
    const playEl = row.matches('[data-play]') ? row : row.querySelector('[data-play]');
    const optEl = row.querySelector('[data-track-options]');
    const slug = row.getAttribute('data-drag-track') || (playEl && playEl.getAttribute('data-play')) || (optEl && optEl.getAttribute('data-track-options')) || '';
    if (!slug) return null;
    const titleEl = row.querySelector('.row-track-copy strong, .create-card-head strong, strong');
    const title = (titleEl && titleEl.textContent || slug).trim();
    return { row, slug, title };
  }

  function startTrackDrag(slug, title) {
    if (dragActive) return;
    dragActive = true;
    suppressNextClickUntil = Date.now() + 500;
    const cached = window.__mixxTrackCache[slug] || null;
    if (window.__JUCE__ && window.__JUCE__.backend && window.__JUCE__.backend.emitEvent) {
      window.__JUCE__.backend.emitEvent('mixxTrackDragStart', {
        slug: String(slug),
        title: String(title),
        audioUrl: cached ? String(cached.audioUrl || '') : '',
        stemsUrl: cached ? String(cached.stemsUrl || '') : '',
        stemsName: cached ? String(cached.stemsName || '') : ''
      });
    }
    fetchTrackBySlug(slug).then((info) => {
      if (info && window.__JUCE__ && window.__JUCE__.backend && window.__JUCE__.backend.emitEvent) {
        window.__JUCE__.backend.emitEvent('mixxTrackDragResolved', info);
      }
    }).catch(() => {});
  }

  document.addEventListener('mousedown', (e) => {
    if (e.button !== 0) return;
    const hit = findDraggableTrackEl(e.target);
    if (!hit) { dragCandidate = null; return; }
    try { window.getSelection()?.removeAllRanges(); } catch (_) {}
    dragCandidate = { slug: hit.slug, title: hit.title, x: e.clientX, y: e.clientY };
    dragActive = false;
    // Pre-fetch track URL immediately on press so it is ready before drop
    fetchTrackBySlug(hit.slug).catch(() => {});
  }, true);

  document.addEventListener('selectstart', (e) => {
    if (dragCandidate || dragActive || findDraggableTrackEl(e.target)) {
      e.preventDefault();
    }
  }, true);

  document.addEventListener('mousemove', (e) => {
    if (!dragCandidate || dragActive) return;
    if (!(e.buttons & 1)) { dragCandidate = null; return; }
    const dx = e.clientX - dragCandidate.x;
    const dy = e.clientY - dragCandidate.y;
    if (dx * dx + dy * dy < 36) return;
    startTrackDrag(dragCandidate.slug, dragCandidate.title);
  }, true);

  document.addEventListener('mouseup', () => {
    if (dragActive) suppressNextClickUntil = Date.now() + 400;
    dragCandidate = null;
    dragActive = false;
  }, true);

  document.addEventListener('click', (e) => {
    const plUp = e.target && e.target.closest ? e.target.closest('#pl-add-upload-btn') : null;
    if (plUp) {
      e.preventDefault();
      e.stopImmediatePropagation();
      e.stopPropagation();
      if (window.__mixxLoading) {
        window.__mixxLoading.show('Preparing your mixx track...', 'Rendering MP3 from mixx for playlist', 0.04, true);
      }
      if (window.__JUCE__ && window.__JUCE__.backend && window.__JUCE__.backend.emitEvent) {
        window.__JUCE__.backend.emitEvent('mixxPlaylistUploadCurrent', {});
      }
      return;
    }
    if (Date.now() < suppressNextClickUntil) {
      e.preventDefault();
      e.stopPropagation();
      return;
    }
    // Clicking a track on Create or inside a Playlist opens its Version History page (where stems/audio can be opened);
    // clicking an album/playlist card still opens the playlist normally.
    const hit = findDraggableTrackEl(e.target);
    if (hit && hit.slug) {
      e.preventDefault();
      e.stopPropagation();
      openVersionHistoryForSlug(hit.slug);
    }
  }, true);

  document.addEventListener('dragstart', (e) => {
    const hit = findDraggableTrackEl(e.target);
    if (hit) {
      e.preventDefault();
      startTrackDrag(hit.slug, hit.title);
    }
  }, true);

  let obsTimer = null;
  function runDomSync() {
    obsTimer = null;
    patchStemsUploader();
    injectPlaylistMixxUpload();
    checkAutoAttachUploadForm();
    injectOpenInMixxButtons();
    injectVersionHistoryMixxButtons();
    syncWebUploadOverlay();
  }
  const obs = new MutationObserver((records) => {
    // Ignore mutations inside our own overlays so we can never self-trigger a microtask loop
    let relevant = false;
    for (const r of records) {
      const node = r.target;
      const el = node && node.nodeType === 1 ? node : (node ? node.parentElement : null);
      if (el && el.closest && el.closest('#__mixx-loading-overlay, #__mixx-stems-pill'))
        continue;
      relevant = true;
      break;
    }
    if (!relevant || obsTimer !== null) return;
    obsTimer = setTimeout(runDomSync, 40);
  });
  function syncRecentRotationToMixx() {
    try {
      if (!window.__JUCE__ || !window.__JUCE__.backend || !window.__JUCE__.backend.emitEvent) return;
      let best = [];
      for (let i = 0; i < localStorage.length; i++) {
        const k = localStorage.key(i);
        if (!k || !k.startsWith('vibez:recent')) continue;
        try {
          const parsed = JSON.parse(localStorage.getItem(k) || '[]');
          if (Array.isArray(parsed) && parsed.length > best.length) best = parsed;
        } catch (_) {}
      }
      if (best.length > 0) {
        const key = best.slice(0, 20).join(',');
        if (window.__mixxLastRecentSync !== key) {
          window.__mixxLastRecentSync = key;
          window.__JUCE__.backend.emitEvent('mixxSyncRecent', { recent: best.slice(0, 20) });
        }
      }
    } catch (_) {}
  }

  window.addEventListener('DOMContentLoaded', () => {
    obs.observe(document.body || document.documentElement, { childList: true, subtree: true, characterData: true, attributes: true, attributeFilter: ['disabled', 'open'] });
    setTimeout(checkAutoAttachUploadForm, 800);
    setTimeout(syncRecentRotationToMixx, 1200);
  });
})();
)JS";
        };

        auto opts = juce::WebBrowserComponent::Options {}
                        .withKeepPageLoadedWhenBrowserIsHidden()
                        .withNativeIntegrationEnabled()
                        .withEventListener ("mixxAutoAttach", [this] (const juce::var&) {
                            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<VibezCreateWebPanel> (this)] {
                                if (safe != nullptr)
                                    safe->attachCurrentProjectWavAndStems();
                            });
                        })
                        .withEventListener ("mixxPlaylistUploadCurrent", [this] (const juce::var&) {
                            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<VibezCreateWebPanel> (this)] {
                                if (safe != nullptr)
                                    safe->uploadCurrentProjectToPlaylist();
                            });
                        })
                        .withEventListener ("mixxSyncRecent", [] (const juce::var& payload) {
                            const auto rec = payload["recent"];
                            if (rec.isArray() && rec.size() > 0)
                            {
                                auto dir = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory)
                                               .getChildFile ("mixx")
                                               .getChildFile ("mixx Likes");
                                dir.createDirectory();
                                dir.getChildFile (".vibez-recent.json").replaceWithText (juce::JSON::toString (rec, false));
                            }
                        })
                        .withEventListener ("mixxOpenMedia", [this] (const juce::var& payload) {
                            const auto url = payload["url"].toString();
                            const auto fileName = payload["fileName"].toString();
                            const bool isProject = (bool) payload["isProject"];
                            const auto slug = payload["slug"].toString();
                            const auto title = payload["title"].toString();
                            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<VibezCreateWebPanel> (this), url, fileName, isProject, slug, title] {
                                if (safe != nullptr && url.isNotEmpty())
                                    safe->downloadAndOpenMedia (url, fileName, isProject, slug, title, std::nullopt);
                            });
                        })
                        .withEventListener ("mixxTrackDragStart", [this] (const juce::var& payload) {
                            const auto slug = payload["slug"].toString();
                            const auto title = payload["title"].toString();
                            const auto audioUrl = payload["audioUrl"].toString();
                            const auto stemsUrl = payload["stemsUrl"].toString();
                            const auto stemsName = payload["stemsName"].toString();
                            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<VibezCreateWebPanel> (this), slug, title, audioUrl, stemsUrl, stemsName] {
                                if (safe != nullptr && slug.isNotEmpty())
                                    safe->beginExternalTrackDrag (slug, title, audioUrl, stemsUrl, stemsName);
                            });
                        })
                        .withEventListener ("mixxTrackDragResolved", [this] (const juce::var& payload) {
                            const auto slug = payload["slug"].toString();
                            const auto title = payload["title"].toString();
                            const auto audioUrl = payload["audioUrl"].toString();
                            const auto stemsUrl = payload["stemsUrl"].toString();
                            const auto stemsName = payload["stemsName"].toString();
                            juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<VibezCreateWebPanel> (this), slug, title, audioUrl, stemsUrl, stemsName] {
                                if (safe != nullptr && slug.isNotEmpty())
                                    safe->resolveExternalTrackDrag (slug, title, audioUrl, stemsUrl, stemsName);
                            });
                        })
                        .withUserScript (buildEmbedUserScript());
        web = std::make_unique<VibezWebView> (*this, opts);
        addAndMakeVisible (*web);
        web->goToURL (vibezapi::apiUrl ("/create"));

        setSize (760, 560);
    }

    ~VibezCreateWebPanel() override
    {
        dragTimer.stopTimer();
        dragGhost.reset();
        if (aliveFlag != nullptr)
            aliveFlag->store (false);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (juce::Colour (0xffdef9e7));
    }

    void resized() override
    {
        if (web != nullptr)
            web->setBounds (getLocalBounds());
    }

    void openCreateTab()
    {
        if (web != nullptr)
            web->evaluateJavascript ("(function(){ var b=document.querySelector('button[data-tab=\"New\"]'); if(b) b.click(); else if(!document.querySelector('.new-creation-page, .create-card-grid')) window.location.href=" + juce::JSON::toString (juce::var (vibezapi::apiUrl ("/create")), false) + "; })();");
    }

private:
    void injectFileIntoWebInputAsync (const juce::File& file, const juce::String& key,
                                      const juce::StringArray& inputIds, const juce::String& mimeType,
                                      std::function<void (bool)> onDone)
    {
        if (web == nullptr || ! file.existsAsFile() || file.getSize() <= 0)
        {
            if (onDone) onDone (false);
            return;
        }
        auto safe = juce::Component::SafePointer<VibezCreateWebPanel> (this);
        auto alive = aliveFlag;
        std::thread ([safe, alive, file, key, inputIds, mimeType, onDone = std::move (onDone)] () mutable {
            juce::MemoryBlock bytes;
            if (! alive->load() || ! file.loadFileAsData (bytes) || bytes.getSize() == 0)
            {
                juce::MessageManager::callAsync ([safe, onDone = std::move (onDone)] {
                    if (safe != nullptr && onDone) onDone (false);
                });
                return;
            }
            constexpr std::size_t kChunkBytes = 768 * 1024;
            const auto* data = static_cast<const std::uint8_t*> (bytes.getData());
            auto chunks = std::make_shared<std::vector<juce::String>>();
            chunks->reserve ((bytes.getSize() + kChunkBytes - 1) / kChunkBytes);
            for (std::size_t off = 0; off < bytes.getSize(); off += kChunkBytes)
            {
                if (! alive->load())
                    return;
                const std::size_t len = std::min (kChunkBytes, bytes.getSize() - off);
                chunks->push_back (juce::Base64::toBase64 (data + off, len));
            }
            juce::MessageManager::callAsync ([safe, alive, chunks, file, key, inputIds, mimeType, onDone = std::move (onDone)] () mutable {
                if (safe == nullptr || ! alive->load() || safe->web == nullptr)
                    return;
                safe->web->evaluateJavascript ("window.__mixxInject && window.__mixxInject.start(" + juce::JSON::toString (juce::var (key)) + ");");
                auto dispatchBatch = std::make_shared<std::function<void (std::size_t)>>();
                *dispatchBatch = [safe, alive, chunks, file, key, inputIds, mimeType, onDone = std::move (onDone), dispatchBatch] (std::size_t idx) mutable {
                    if (safe == nullptr || ! alive->load() || safe->web == nullptr)
                        return;
                    // Send 4 chunks per message-loop turn so WKWebView stays responsive and keeps painting the progress overlay
                    const std::size_t end = std::min (chunks->size(), idx + 4);
                    for (std::size_t i = idx; i < end; ++i)
                    {
                        safe->web->evaluateJavascript ("window.__mixxInject && window.__mixxInject.push("
                                                       + juce::JSON::toString (juce::var (key)) + ","
                                                       + juce::JSON::toString (juce::var ((*chunks)[i])) + ");");
                    }
                    if (end < chunks->size())
                    {
                        juce::MessageManager::callAsync ([dispatchBatch, end] { (*dispatchBatch) (end); });
                        return;
                    }
                    juce::Array<juce::var> idsVar;
                    for (const auto& id : inputIds)
                        idsVar.add (id);
                    safe->web->evaluateJavascript ("window.__mixxInject && window.__mixxInject.finish("
                                                   + juce::JSON::toString (juce::var (key)) + ","
                                                   + juce::JSON::toString (juce::var (idsVar)) + ","
                                                   + juce::JSON::toString (juce::var (file.getFileName())) + ","
                                                   + juce::JSON::toString (juce::var (mimeType)) + ");");
                    if (onDone)
                        onDone (true);
                };
                (*dispatchBatch) (0);
            });
        }).detach();
    }

    void setWebLoading (const juce::String& title, const juce::String& sub, double progress = -1.0)
    {
        if (web == nullptr) return;
        web->evaluateJavascript ("window.__mixxLoading && window.__mixxLoading.show("
                                 + juce::JSON::toString (juce::var (title)) + ","
                                 + juce::JSON::toString (juce::var (sub)) + ","
                                 + juce::String (progress, 3) + ",true);");
    }

    void hideWebLoading()
    {
        if (web == nullptr) return;
        web->evaluateJavascript ("window.__mixxLoading && window.__mixxLoading.hide(true);");
    }

    void setWebStemsStatus (const juce::String& text, bool active)
    {
        if (web == nullptr) return;
        web->evaluateJavascript ("window.__mixxLoading && window.__mixxLoading.setStemsStatus("
                                 + juce::JSON::toString (juce::var (text)) + ","
                                 + (active ? "true" : "false") + ");");
    }

    juce::String buildSmartTrackStem() const
    {
        auto rawTitle = callbacks.currentProjectName ? callbacks.currentProjectName().trim() : juce::String();
        if (rawTitle.endsWithIgnoreCase (".mixx"))
            rawTitle = rawTitle.dropLastCharacters (5).trim();

        const bool isUntitled = rawTitle.isEmpty()
                             || rawTitle.equalsIgnoreCase ("untitled")
                             || rawTitle.equalsIgnoreCase ("mixx-project");
        if (! isUntitled)
            return juce::File::createLegalFileName (rawTitle);

        auto sess = vibezapi::loadSession();
        auto prodName = sess.username.trim();
        if (prodName.startsWithChar ('@'))
            prodName = prodName.substring (1).trim();
        if (prodName.isEmpty())
            prodName = juce::SystemStats::getLogonName().trim();
        if (prodName.isEmpty())
            prodName = "mixx";

        const auto now = juce::Time::getCurrentTime();
        const auto dateTimePart = now.formatted ("%Y%m%d %H%M");
        const double bpm = callbacks.currentProjectBpm ? callbacks.currentProjectBpm() : 0.0;
        const auto bpmPart = bpm > 10.0 ? (juce::String (juce::roundToInt (bpm)) + "bpm") : juce::String();
        const auto keyPart = callbacks.currentProjectKey ? callbacks.currentProjectKey().trim() : juce::String();

        juce::String out = prodName + " - " + dateTimePart;
        if (bpmPart.isNotEmpty())
            out += " " + bpmPart;
        if (keyPart.isNotEmpty())
            out += " " + keyPart;
        return juce::File::createLegalFileName (out);
    }

    void attachCurrentProjectWavAndStems()
    {
        if (attachingProject)
            return;
        attachingProject = true;
        exportZipBtn.setEnabled (false);
        statusText = "Rendering MP3 & packaging mixx stems (.zip)...";
        repaint();

        const auto outDir = mixx::platform::projectsOnlineFolder();
        outDir.createDirectory();
        const auto stem = buildSmartTrackStem();
        const auto targetMp3 = outDir.getChildFile (stem + ".mp3");

        setWebLoading ("Rendering " + stem + ".mp3...", "Bouncing track audio from mixx (0%)", 0.06);

        auto safe = juce::Component::SafePointer<VibezCreateWebPanel> (this);
        auto alive = aliveFlag;

        auto onProgress = [safe, stem] (double p) {
            if (safe == nullptr) return;
            const double clamped = juce::jlimit (0.0, 1.0, p);
            const double scaled = 0.06 + clamped * 0.74;
            safe->setWebLoading ("Rendering " + stem + ".mp3...",
                                 "Bouncing track audio (" + juce::String (juce::roundToInt (clamped * 100.0)) + "%)",
                                 scaled);
        };

        // Background non-blocking stems packaging + native Firebase upload (zero WebKit base64 stall!)
        auto startStemsAttach = [safe, alive, outDir, stem] () {
            if (safe == nullptr || ! alive->load()) return;
            safe->setWebStemsStatus ("Attaching project stems...", true);

            auto onZipDone = [safe, alive, stem] (bool zipOk, juce::File writtenZip, juce::String zipErr) {
                if (safe == nullptr || ! alive->load()) return;
                juce::ignoreUnused (zipErr);
                if (! zipOk || ! writtenZip.existsAsFile() || writtenZip.getSize() <= 0)
                {
                    safe->attachingProject = false;
                    safe->exportZipBtn.setEnabled (true);
                    safe->setWebStemsStatus ("", false);
                    return;
                }

                safe->setWebStemsStatus ("Attaching project stems (" + juce::String (juce::jmax<juce::int64> (1, writtenZip.getSize() / (1024 * 1024))) + " MB)...", true);
                std::thread ([safe, alive, stem, writtenZip] {
                    auto sess = vibezapi::loadSession();
                    if (! alive->load() || ! sess.signedIn || sess.uid.isEmpty())
                    {
                        juce::MessageManager::callAsync ([safe] {
                            if (safe == nullptr) return;
                            safe->attachingProject = false;
                            safe->exportZipBtn.setEnabled (true);
                            safe->setWebStemsStatus ("", false);
                        });
                        return;
                    }
                    const auto slug = vibezapi::sanitizeTrackSlug (stem);
                    juce::String stemsUrl;
                    const auto res = vibezapi::uploadStemsToPublicApi (sess, writtenZip, slug, stemsUrl);
                    juce::MessageManager::callAsync ([safe, alive, writtenZip, res, stemsUrl] {
                        if (safe == nullptr || ! alive->load()) return;
                        safe->attachingProject = false;
                        safe->exportZipBtn.setEnabled (true);
                        if (res.wasOk() && stemsUrl.isNotEmpty() && safe->web != nullptr)
                        {
                            safe->web->evaluateJavascript ("window.__mixxAttachPreuploadedStems && window.__mixxAttachPreuploadedStems("
                                                           + juce::JSON::toString (juce::var (writtenZip.getFileName())) + ","
                                                           + juce::JSON::toString (juce::var (stemsUrl)) + ");");
                            safe->setWebStemsStatus ("Attached: " + writtenZip.getFileName(), false);
                            safe->statusText = "Attached " + writtenZip.getFileName();
                        }
                        else
                        {
                            safe->setWebStemsStatus ("", false);
                            safe->statusText = "Stems upload failed: " + res.getErrorMessage();
                        }
                        safe->repaint();
                    });
                }).detach();
            };

            if (safe->callbacks.onPackageCurrentProjectAsync)
            {
                safe->callbacks.onPackageCurrentProjectAsync (outDir, stem, std::move (onZipDone));
            }
            else if (safe->callbacks.onPackageCurrentProject)
            {
                juce::File writtenZip;
                const bool ok = safe->callbacks.onPackageCurrentProject (outDir, stem, writtenZip);
                onZipDone (ok, writtenZip, {});
            }
            else
            {
                onZipDone (false, {}, {});
            }
        };

        auto afterRender = [safe, alive, targetMp3, startStemsAttach] (bool audioOk, juce::String audioErr) mutable {
            if (safe == nullptr || ! alive->load()) return;
            const bool hasAudio = audioOk && targetMp3.existsAsFile() && targetMp3.getSize() > 0;
            if (hasAudio)
            {
                safe->setWebLoading ("Attaching " + targetMp3.getFileName() + "...", "Attaching track audio", 0.90);
                safe->injectFileIntoWebInputAsync (targetMp3, "audio", { "upload-audio-file" }, "audio/mpeg",
                                                   [safe, targetMp3, startStemsAttach = std::move (startStemsAttach)] (bool) mutable {
                                                       if (safe == nullptr) return;
                                                       // Unlock the form right away so user can edit Name/Cover/Tags while stems attach!
                                                       safe->hideWebLoading();
                                                       safe->statusText = "Attached " + targetMp3.getFileName();
                                                       safe->repaint();
                                                       startStemsAttach();
                                                   });
            }
            else
            {
                safe->hideWebLoading();
                safe->statusText = audioErr.isNotEmpty() ? ("Audio render: " + audioErr) : juce::String();
                safe->repaint();
                startStemsAttach();
            }
        };

        if (callbacks.onRenderCurrentProjectWav)
            callbacks.onRenderCurrentProjectWav (targetMp3, std::move (onProgress), std::move (afterRender));
        else
            afterRender (false, "Audio renderer unavailable");
    }

    void uploadCurrentProjectToPlaylist()
    {
        if (attachingProject)
            return;
        attachingProject = true;
        exportZipBtn.setEnabled (false);
        statusText = "Rendering MP3 for playlist...";
        repaint();

        const auto outDir = mixx::platform::projectsOnlineFolder();
        outDir.createDirectory();
        const auto stem = buildSmartTrackStem();
        const auto targetMp3 = outDir.getChildFile (stem + ".mp3");
        const double bpm = callbacks.currentProjectBpm ? callbacks.currentProjectBpm() : 0.0;
        const auto key = callbacks.currentProjectKey ? callbacks.currentProjectKey().trim() : juce::String();

        setWebLoading ("Rendering " + stem + ".mp3...", "Bouncing current mixx track for playlist (0%)", 0.06);

        auto safe = juce::Component::SafePointer<VibezCreateWebPanel> (this);
        auto alive = aliveFlag;

        auto onProgress = [safe, stem] (double p) {
            if (safe == nullptr) return;
            const double clamped = juce::jlimit (0.0, 1.0, p);
            const double scaled = 0.06 + clamped * 0.78;
            safe->setWebLoading ("Rendering " + stem + ".mp3...",
                                 "Bouncing track audio (" + juce::String (juce::roundToInt (clamped * 100.0)) + "%)",
                                 scaled);
        };

        auto startStemsAttach = [safe, alive, outDir, stem] () {
            if (safe == nullptr || ! alive->load()) return;
            safe->setWebStemsStatus ("Attaching project stems...", true);

            auto onZipDone = [safe, alive, stem] (bool zipOk, juce::File writtenZip, juce::String zipErr) {
                if (safe == nullptr || ! alive->load()) return;
                juce::ignoreUnused (zipErr);
                if (! zipOk || ! writtenZip.existsAsFile() || writtenZip.getSize() <= 0)
                {
                    safe->attachingProject = false;
                    safe->exportZipBtn.setEnabled (true);
                    safe->setWebStemsStatus ("", false);
                    return;
                }

                safe->setWebStemsStatus ("Uploading project stems (" + juce::String (juce::jmax<juce::int64> (1, writtenZip.getSize() / (1024 * 1024))) + " MB)...", true);
                std::thread ([safe, alive, stem, writtenZip] {
                    auto sess = vibezapi::loadSession();
                    if (! alive->load() || ! sess.signedIn || sess.uid.isEmpty())
                    {
                        juce::MessageManager::callAsync ([safe] {
                            if (safe == nullptr) return;
                            safe->attachingProject = false;
                            safe->exportZipBtn.setEnabled (true);
                            safe->setWebStemsStatus ("", false);
                        });
                        return;
                    }
                    const auto slug = vibezapi::sanitizeTrackSlug (stem);
                    juce::String stemsUrl;
                    const auto res = vibezapi::uploadStemsToPublicApi (sess, writtenZip, slug, stemsUrl);
                    juce::MessageManager::callAsync ([safe, alive, stem, writtenZip, res, stemsUrl] {
                        if (safe == nullptr || ! alive->load()) return;
                        safe->attachingProject = false;
                        safe->exportZipBtn.setEnabled (true);
                        if (res.wasOk() && stemsUrl.isNotEmpty() && safe->web != nullptr)
                        {
                            safe->web->evaluateJavascript ("window.__mixxAttachPlaylistStems && window.__mixxAttachPlaylistStems("
                                                           + juce::JSON::toString (juce::var (stem)) + ","
                                                           + juce::JSON::toString (juce::var (stemsUrl)) + ","
                                                           + juce::JSON::toString (juce::var (writtenZip.getFileName())) + ");");
                            safe->setWebStemsStatus ("Attached: " + writtenZip.getFileName(), false);
                            safe->statusText = "Attached " + writtenZip.getFileName();
                        }
                        else
                        {
                            safe->setWebStemsStatus ("", false);
                            safe->statusText = "Stems upload failed: " + res.getErrorMessage();
                        }
                        safe->repaint();
                    });
                }).detach();
            };

            if (safe->callbacks.onPackageCurrentProjectAsync)
                safe->callbacks.onPackageCurrentProjectAsync (outDir, stem, std::move (onZipDone));
            else if (safe->callbacks.onPackageCurrentProject)
            {
                juce::File writtenZip;
                const bool ok = safe->callbacks.onPackageCurrentProject (outDir, stem, writtenZip);
                onZipDone (ok, writtenZip, {});
            }
            else
                onZipDone (false, {}, {});
        };

        auto afterRender = [safe, alive, stem, bpm, key, targetMp3, startStemsAttach] (bool audioOk, juce::String audioErr) mutable {
            if (safe == nullptr || ! alive->load()) return;
            const bool hasAudio = audioOk && targetMp3.existsAsFile() && targetMp3.getSize() > 0;
            if (hasAudio && safe->web != nullptr)
            {
                safe->web->evaluateJavascript ("window.__mixxSetPlaylistTrackMeta && window.__mixxSetPlaylistTrackMeta("
                                               + juce::JSON::toString (juce::var (stem)) + ","
                                               + juce::String (bpm, 2) + ","
                                               + juce::JSON::toString (juce::var (key)) + ");");
                safe->setWebLoading ("Adding " + targetMp3.getFileName() + " to playlist...", "Uploading track audio", 0.92);
                safe->injectFileIntoWebInputAsync (targetMp3, "pl_audio", { "pl-add-upload-input" }, "audio/mpeg",
                                                   [safe, targetMp3, startStemsAttach = std::move (startStemsAttach)] (bool) mutable {
                                                       if (safe == nullptr) return;
                                                       safe->hideWebLoading();
                                                       safe->statusText = "Added " + targetMp3.getFileName() + " to playlist";
                                                       safe->repaint();
                                                       startStemsAttach();
                                                   });
            }
            else
            {
                safe->attachingProject = false;
                safe->exportZipBtn.setEnabled (true);
                safe->hideWebLoading();
                safe->statusText = audioErr.isNotEmpty() ? ("Audio render: " + audioErr) : juce::String();
                safe->repaint();
            }
        };

        if (callbacks.onRenderCurrentProjectWav)
            callbacks.onRenderCurrentProjectWav (targetMp3, std::move (onProgress), std::move (afterRender));
        else
            afterRender (false, "Audio renderer unavailable");
    }

    static bool isProjectDownloadUrl (const juce::String& url)
    {
        const auto lower = url.toLowerCase();
        if (! lower.startsWith ("http://") && ! lower.startsWith ("https://"))
            return false;
        const auto pathPart = lower.upToFirstOccurrenceOf ("?", false, false);
        if (pathPart.endsWith (".zip") || pathPart.endsWith (".mixx") || pathPart.endsWith (".flp"))
            return true;
        return false;
    }

    void downloadAndOpenProjectUrl (const juce::String& url)
    {
        downloadAndOpenMedia (url, {}, true, {}, {}, std::nullopt);
    }

    void downloadAndOpenMedia (const juce::String& url, const juce::String& preferredName, bool isProject,
                               const juce::String& slugHint, const juce::String& titleHint,
                               std::optional<juce::Point<int>> dropScreenPos)
    {
        if (url.isEmpty())
        {
            hideWebLoading();
            return;
        }
        statusText = "Downloading " + (titleHint.isNotEmpty() ? titleHint : juce::String ("file")) + "...";
        repaint();
        if (! dropScreenPos.has_value())
            setWebLoading ("Opening in mixx...", "Downloading " + (titleHint.isNotEmpty() ? titleHint : juce::String ("file")), -1.0);
        else
            setWebStemsStatus ("Dropping " + (titleHint.isNotEmpty() ? titleHint : juce::String ("track")) + " into mixx...", true);

        auto safe = juce::Component::SafePointer<VibezCreateWebPanel> (this);
        auto alive = aliveFlag;
        std::thread ([safe, alive, url, preferredName, isProject, slugHint, titleHint, dropScreenPos] {
            int code = 0;
            auto opts = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inAddress)
                            .withNumRedirectsToFollow (4)
                            .withConnectionTimeoutMs (120000)
                            .withStatusCode (&code);
            juce::File downloaded;
            juce::String slug = slugHint;
            juce::String title = titleHint;
            bool ok = false;
            if (auto stream = juce::URL::createWithoutParsing (url).createInputStream (opts);
                stream != nullptr && code >= 200 && code < 300)
            {
                juce::MemoryBlock data;
                stream->readIntoMemoryBlock (data, 512 * 1024 * 1024);
                if (data.getSize() > 0)
                {
                    const auto dlDir = mixx::platform::projectsOnlineFolder();
                    dlDir.createDirectory();
                    auto rawName = preferredName;
                    if (rawName.isEmpty())
                    {
                        rawName = juce::URL::removeEscapeChars (url.upToFirstOccurrenceOf ("?", false, false).fromLastOccurrenceOf ("/", false, false));
                        if (rawName.contains ("/")) rawName = rawName.fromLastOccurrenceOf ("/", false, false);
                    }
                    auto ext = rawName.containsChar ('.') ? rawName.fromLastOccurrenceOf (".", true, false).toLowerCase() : juce::String();
                    if (data.getSize() >= 4)
                    {
                        const auto* bytes = static_cast<const std::uint8_t*> (data.getData());
                        if (bytes[0] == 'P' && bytes[1] == 'K' && bytes[2] == 0x03 && bytes[3] == 0x04)
                            ext = ".zip";
                        else if (bytes[0] == 'F' && bytes[1] == 'L' && bytes[2] == 'h' && bytes[3] == 'd')
                            ext = ".flp";
                        else if (data.getSize() >= 12
                                 && bytes[0] == 'R' && bytes[1] == 'I' && bytes[2] == 'F' && bytes[3] == 'F'
                                 && bytes[8] == 'W' && bytes[9] == 'A' && bytes[10] == 'V' && bytes[11] == 'E')
                            ext = ".wav";
                        else if (bytes[0] == 'f' && bytes[1] == 'L' && bytes[2] == 'a' && bytes[3] == 'C')
                            ext = ".flac";
                        else if (bytes[0] == 'O' && bytes[1] == 'g' && bytes[2] == 'g' && bytes[3] == 'S')
                            ext = ".ogg";
                    }
                    if (ext.isEmpty() || ext.length() > 6)
                        ext = isProject ? ".zip" : ".mp3";
                    auto baseName = titleHint.isNotEmpty() ? titleHint : rawName.upToLastOccurrenceOf (".", false, false);
                    auto safeName = juce::File::createLegalFileName (baseName);
                    if (safeName.isEmpty()) safeName = isProject ? "vibez-project" : "vibez-track";
                    if (! safeName.endsWithIgnoreCase (ext))
                        safeName += ext;
                    downloaded = dlDir.getChildFile (safeName);
                    ok = downloaded.replaceWithData (data.getData(), data.getSize());
                    if (title.isEmpty()) title = downloaded.getFileNameWithoutExtension();
                    if (slug.isEmpty()) slug = vibezapi::sanitizeTrackSlug (title);
                }
            }
            juce::MessageManager::callAsync ([safe, alive, ok, downloaded, isProject, slug, title, dropScreenPos] {
                if (safe == nullptr || ! alive->load()) return;
                if (! dropScreenPos.has_value())
                    safe->hideWebLoading();
                else
                    safe->setWebStemsStatus ("", false);

                if (! ok || ! downloaded.existsAsFile())
                {
                    safe->statusText = "Could not download file.";
                    safe->repaint();
                    return;
                }

                const bool isAudioExt = downloaded.hasFileExtension (".wav;.mp3;.flac;.ogg;.aif;.aiff;.m4a;.wv");
                const bool looksProject = ! isAudioExt
                                          && (isProject || downloaded.hasFileExtension (".zip;.mixx;.lynx;.flp;.als;.flm;.dawproject;.mid;.midi"));
                safe->statusText = "Opened " + downloaded.getFileName();
                safe->repaint();

                if (dropScreenPos.has_value() && safe->callbacks.onDropMediaAtScreenPos)
                {
                    safe->callbacks.onDropMediaAtScreenPos (downloaded, *dropScreenPos, looksProject);
                    return;
                }

                if (looksProject)
                {
                    if (safe->callbacks.onOpenCloudProject)
                        safe->callbacks.onOpenCloudProject (downloaded, slug, title);
                    else if (safe->callbacks.onOpenProject)
                        safe->callbacks.onOpenProject (downloaded);
                }
                else
                {
                    if (safe->callbacks.onOpenAudioFile)
                        safe->callbacks.onOpenAudioFile (downloaded);
                    else if (safe->callbacks.onOpenProject)
                        safe->callbacks.onOpenProject (downloaded);
                }
            });
        }).detach();
    }

    struct PendingExternalDrag
    {
        bool active = false;
        bool droppedWaitingResolve = false;
        juce::String slug, title, audioUrl, stemsUrl, stemsName;
        juce::Point<int> pendingDropPos;
    };

    class DragGhost final : public juce::Component
    {
    public:
        explicit DragGhost (const juce::String& labelText) : label (labelText)
        {
            setInterceptsMouseClicks (false, false);
            setOpaque (false);
            setAlwaysOnTop (true);
            const int w = juce::jlimit (160, 360, juce::roundToInt (juce::Font (juce::FontOptions (12.0f, juce::Font::bold)).getStringWidthFloat (label) + 34.0f));
            setSize (w, 30);
            addToDesktop (juce::ComponentPeer::windowIsTemporary | juce::ComponentPeer::windowIgnoresMouseClicks | juce::ComponentPeer::windowIgnoresKeyPresses);
            setVisible (true);
        }
        ~DragGhost() override { removeFromDesktop(); }
        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat();
            g.setColour (juce::Colour (0xeb111614));
            g.fillRect (r);
            g.setColour (juce::Colour (0xff00ff96));
            g.drawRect (r.reduced (0.5f), 1.5f);
            g.setColour (juce::Colour (0xffeafff4));
            g.setFont (juce::Font (juce::FontOptions (12.0f, juce::Font::bold)));
            g.drawFittedText (label, getLocalBounds().reduced (10, 0), juce::Justification::centredLeft, 1);
        }
    private:
        juce::String label;
    };

    void beginExternalTrackDrag (const juce::String& slug, const juce::String& title,
                                 const juce::String& audioUrl, const juce::String& stemsUrl, const juce::String& stemsName)
    {
        pendingDrag = {};
        pendingDrag.active = true;
        pendingDrag.slug = slug;
        pendingDrag.title = title;
        pendingDrag.audioUrl = audioUrl;
        pendingDrag.stemsUrl = stemsUrl;
        pendingDrag.stemsName = stemsName;

        dragGhost = std::make_unique<DragGhost> (title.isNotEmpty() ? title : slug);
        const auto pos = juce::Desktop::getInstance().getMainMouseSource().getScreenPosition().roundToInt();
        dragGhost->setTopLeftPosition (pos.x + 14, pos.y - 15);
        dragTimer.startTimerHz (60);
    }

    void resolveExternalTrackDrag (const juce::String& slug, const juce::String& title,
                                   const juce::String& audioUrl, const juce::String& stemsUrl, const juce::String& stemsName)
    {
        if (pendingDrag.slug != slug)
            return;
        if (title.isNotEmpty()) pendingDrag.title = title;
        if (audioUrl.isNotEmpty()) pendingDrag.audioUrl = audioUrl;
        if (stemsUrl.isNotEmpty()) pendingDrag.stemsUrl = stemsUrl;
        if (stemsName.isNotEmpty()) pendingDrag.stemsName = stemsName;

        if (pendingDrag.droppedWaitingResolve)
        {
            const auto dropPos = pendingDrag.pendingDropPos;
            const auto d = pendingDrag;
            pendingDrag = {};
            executeExternalDrop (d, dropPos);
        }
    }

    static bool isLeftMousePhysicallyDown() noexcept
    {
       #if JUCE_MAC
        return CGEventSourceButtonState (kCGEventSourceStateCombinedSessionState, kCGMouseButtonLeft);
       #else
        return juce::ModifierKeys::getCurrentModifiersRealtime().isAnyMouseButtonDown();
       #endif
    }

    void tickExternalDrag()
    {
        if (! pendingDrag.active)
        {
            dragTimer.stopTimer();
            dragGhost.reset();
            return;
        }
        const auto pos = juce::Desktop::getMousePosition();
        if (dragGhost != nullptr)
            dragGhost->setTopLeftPosition (pos.x + 14, pos.y - 15);

        if (! isLeftMousePhysicallyDown())
        {
            dragTimer.stopTimer();
            dragGhost.reset();
            pendingDrag.active = false;

            auto* top = getTopLevelComponent();
            const bool insideCreate = top != nullptr && top->getScreenBounds().contains (pos);
            if (insideCreate)
            {
                pendingDrag = {};
                return;
            }
            if (pendingDrag.audioUrl.isNotEmpty() || pendingDrag.stemsUrl.isNotEmpty())
            {
                const auto d = pendingDrag;
                pendingDrag = {};
                executeExternalDrop (d, pos);
            }
            else
            {
                pendingDrag.droppedWaitingResolve = true;
                pendingDrag.pendingDropPos = pos;
            }
        }
    }

    void executeExternalDrop (const PendingExternalDrag& d, juce::Point<int> screenPos)
    {
        const bool hasAudio = d.audioUrl.isNotEmpty();
        const auto url = hasAudio ? d.audioUrl : d.stemsUrl;
        const bool isProj = ! hasAudio && d.stemsUrl.isNotEmpty();
        const auto name = isProj ? d.stemsName : juce::String();
        if (url.isNotEmpty())
            downloadAndOpenMedia (url, name, isProj, d.slug, d.title, screenPos);
    }

    class VibezWebView final : public juce::WebBrowserComponent
    {
    public:
        VibezWebView (VibezCreateWebPanel& o, const Options& opts)
            : juce::WebBrowserComponent (opts), owner (o) {}

        bool pageAboutToLoad (const juce::String& newURL) override
        {
            if (isProjectDownloadUrl (newURL))
            {
                owner.downloadAndOpenProjectUrl (newURL);
                return false;
            }
            // Note: JUCE invokes pageAboutToLoad for subframes (Stripe/AdSense/reCAPTCHA iframes) too;
            // never redirect based on newURL.contains("vibez.audio") here — main-frame route pinning is
            // handled safely in JS (forMainFrameOnly: YES).
            if (newURL.startsWith ("https://vibez.audio/"))
                owner.currentUrl = newURL;
            return true;
        }

        void newWindowAttemptingToLoad (const juce::String& url) override
        {
            if (isProjectDownloadUrl (url))
            {
                owner.downloadAndOpenProjectUrl (url);
                return;
            }
            if (url.contains ("vibez.audio") || url.contains ("accounts.google.com"))
                goToURL (url);
            else
                juce::URL (url).launchInDefaultBrowser();
        }

    private:
        VibezCreateWebPanel& owner;
    };

    VibezCreateExplorer::Callbacks callbacks;
    juce::TextButton backBtn, fwdBtn, reloadBtn, createBtn, exportZipBtn, openBrowserBtn;
    juce::String currentUrl, statusText;
    bool attachingProject = false;
    std::shared_ptr<std::atomic<bool>> aliveFlag = std::make_shared<std::atomic<bool>> (true);
    PendingExternalDrag pendingDrag;
    std::unique_ptr<DragGhost> dragGhost;
    juce::TimedCallback dragTimer { [this] { tickExternalDrag(); } };
    std::unique_ptr<VibezWebView> web;
};
#endif

class VibezCreateWindow final : public juce::DocumentWindow
{
public:
    explicit VibezCreateWindow (VibezCreateExplorer::Callbacks cb)
        : juce::DocumentWindow (juce::String::fromUTF8 ("mixx / Create \xe2\x80\x94 vibez"), juce::Colour (0xffdef9e7),
                                DocumentWindow::closeButton | DocumentWindow::minimiseButton)
    {
        setUsingNativeTitleBar (true);
        getProperties().set ("lynxOwnKeys", true);
       #if MIXX_HAS_MODERN_WEBVIEW
        setContentOwned (new VibezCreateWebPanel (std::move (cb)), true);
       #else
        setContentOwned (new VibezCreateExplorer (std::move (cb)), true);
       #endif
        setResizable (true, false);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
        keepAboveMainWindow (*this);
        toFront (true);
        activeWindowPtr() = this;
    }
    ~VibezCreateWindow() override
    {
        if (activeWindowPtr() == this)
            activeWindowPtr() = nullptr;
    }
    void closeButtonPressed() override
    {
        clearContentComponent();
        setVisible (false);
    }
    void openCreateTab()
    {
       #if MIXX_HAS_MODERN_WEBVIEW
        if (auto* p = dynamic_cast<VibezCreateWebPanel*> (getContentComponent()))
            p->openCreateTab();
       #endif
    }
    static void closeAndClearActive()
    {
        if (auto* w = activeWindowPtr())
        {
            w->clearContentComponent();
            w->setVisible (false);
        }
    }
private:
    static VibezCreateWindow*& activeWindowPtr()
    {
        static VibezCreateWindow* ptr = nullptr;
        return ptr;
    }
};

#if MIXX_HAS_MODERN_WEBVIEW
class VibezPurchaseWebPanel final : public juce::Component
{
public:
    VibezPurchaseWebPanel (const juce::String& initialUrl, const juce::String& trackSlug,
                           const juce::String& trackTitle, const juce::String& trackArtist)
    {
        auto buildPurchaseScript = [trackSlug, trackTitle, trackArtist] () -> juce::String {
            const auto sess = vibezapi::loadSession();
            auto* targetObj = new juce::DynamicObject();
            targetObj->setProperty ("slug", trackSlug);
            targetObj->setProperty ("title", trackTitle);
            targetObj->setProperty ("artist", trackArtist);

            const auto apiBaseJson = juce::JSON::toString (juce::var (vibezapi::apiBaseUrl()), false);
            const auto bearerJson = juce::JSON::toString (juce::var (vibezapi::bearerToken (sess)), false);
            const juce::String targetJson = juce::JSON::toString (juce::var (targetObj), true);
            const juce::String mixxSignedInStr = (sess.signedIn && sess.uid.isNotEmpty()) ? "true" : "false";

            return vibezapi::buildWebAuthSyncScript (sess) + R"JS(
(function() {
  const mixxApiBase = )JS" + apiBaseJson + R"JS(;
  const mixxBearerToken = )JS" + bearerJson + R"JS(;
  const mixxTarget = )JS" + targetJson + R"JS(;
  const mixxSignedIn = )JS" + mixxSignedInStr + R"JS(;

  // Hide top nav bar, left media player / Recommended sidebar, mobile tabbars, and floating cart button — Cart only!
  const css = `
    html body #app-header,
    html body[data-page="desktop-app"] #app-header,
    html body[data-phone-app] #app-header,
    html body #audio-progress-bar,
    html body #desktop-player,
    html body #mobile-mini-player,
    html body #mobile-tabbar,
    html body .mobile-tabbar,
    html body #floating-cart-btn {
      display: none !important;
    }
    html, body {
      margin: 0 !important;
      padding: 0 !important;
      overflow: hidden !important;
      height: 100% !important;
    }
    main.workbench, section.device {
      display: block !important;
      grid-template-columns: 1fr !important;
      grid-template-rows: 1fr !important;
      width: 100vw !important;
      max-width: 100vw !important;
      height: 100vh !important;
      min-height: 100vh !important;
      margin: 0 !important;
      padding: 0 !important;
      border: 0 !important;
      box-shadow: none !important;
    }
    #screen {
      grid-column: 1 / -1 !important;
      grid-row: 1 / -1 !important;
      width: 100% !important;
      max-width: 100% !important;
      height: 100vh !important;
      margin: 0 !important;
      padding: 18px 20px 28px 20px !important;
      box-sizing: border-box !important;
      overflow-y: auto !important;
    }
    dialog#info-sheet[open], dialog#activity-sheet[open] {
      max-width: calc(100vw - 32px) !important;
      width: min(460px, calc(100vw - 32px)) !important;
      margin: auto !important;
    }
    #__mixx-cart-loader {
      position: fixed;
      inset: 0;
      z-index: 99998;
      background: #def9e7;
      display: flex;
      flex-direction: column;
      align-items: center;
      justify-content: center;
      gap: 10px;
      font-family: Arial, -apple-system, BlinkMacSystemFont, sans-serif;
      color: #0b1a12;
      font-size: 13px;
      font-weight: 600;
    }
    #__mixx-not-for-sale {
      margin-bottom: 16px;
      padding: 16px 18px;
      background: #ffffff;
      border: 1px solid rgba(11, 26, 18, 0.16);
      font-family: Arial, -apple-system, BlinkMacSystemFont, sans-serif;
      color: #0b1a12;
      display: grid;
      gap: 10px;
    }
    #__mixx-not-for-sale h3 {
      margin: 0;
      font-size: 15px;
      font-weight: 700;
    }
    #__mixx-not-for-sale p {
      margin: 0;
      font-size: 13px;
      line-height: 1.45;
      color: rgba(11, 26, 18, 0.78);
    }
    #__mixx-not-for-sale .mixx-nfs-actions {
      display: flex;
      gap: 8px;
      flex-wrap: wrap;
      margin-top: 2px;
    }
    #__mixx-not-for-sale button.mixx-dm-btn {
      appearance: none;
      border: 0;
      background: #10b981;
      color: #052e16;
      font-family: Arial, sans-serif;
      font-size: 13px;
      font-weight: 700;
      padding: 9px 14px;
      cursor: pointer;
    }
    #__mixx-not-for-sale button.mixx-dm-btn:hover {
      background: #059669;
      color: #ffffff;
    }
  `;

  function injectStyle() {
    const existing = document.getElementById('__mixx-purchase-css');
    if (existing) {
      if (document.head && existing.parentNode === document.head && document.head.lastElementChild !== existing)
        document.head.appendChild(existing);
      return;
    }
    const st = document.createElement('style');
    st.id = '__mixx-purchase-css';
    st.textContent = css;
    (document.head || document.documentElement).appendChild(st);
  }
  injectStyle();

  function showLoader(msg) {
    let el = document.getElementById('__mixx-cart-loader');
    if (!el && document.body) {
      el = document.createElement('div');
      el.id = '__mixx-cart-loader';
      document.body.appendChild(el);
    }
    if (el) el.textContent = msg || 'Loading cart...';
  }
  function hideLoader() {
    const el = document.getElementById('__mixx-cart-loader');
    if (el) el.remove();
  }

  let trackMeta = {
    checked: false,
    forSale: null,
    authUserId: '',
    artistHandle: '',
    artistName: mixxTarget.artist || '',
    title: mixxTarget.title || ''
  };
  let notForSaleRendered = false;
  let licenseModalOpened = false;
  let cartActivated = false;

  function fetchTrackSaleStatus() {
    const slug = (mixxTarget && mixxTarget.slug) ? String(mixxTarget.slug).trim() : '';
    if (!slug) {
      trackMeta.checked = true;
      return Promise.resolve();
    }
    const qUrl = 'https://firestore.googleapis.com/v1/projects/vibez-73/databases/(default)/documents:runQuery';
    const body = JSON.stringify({
      structuredQuery: {
        from: [{ collectionId: 'tracks' }],
        where: {
          fieldFilter: {
            field: { fieldPath: 'slug' },
            op: 'EQUAL',
            value: { stringValue: slug }
          }
        },
        limit: 1
      }
    });
    const fStr = (f, k) => (f && f[k] && (f[k].stringValue || f[k].integerValue || f[k].doubleValue))
                            ? String(f[k].stringValue || f[k].integerValue || f[k].doubleValue).trim() : '';
    const fBool = (f, k) => Boolean(f && f[k] && f[k].booleanValue === true);
    return fetch(qUrl, { method: 'POST', headers: { 'Content-Type': 'application/json' }, body })
      .then((r) => r.ok ? r.json() : null)
      .then((rows) => {
        trackMeta.checked = true;
        if (!Array.isArray(rows) || !rows.length || !rows[0].document || !rows[0].document.fields) return;
        const f = rows[0].document.fields;
        trackMeta.authUserId = fStr(f, 'auth_user_id');
        trackMeta.artistHandle = fStr(f, 'artist_handle') || fStr(f, 'handle') || fStr(f, 'username');
        if (fStr(f, 'artist_name')) trackMeta.artistName = fStr(f, 'artist_name');
        if (fStr(f, 'title')) trackMeta.title = fStr(f, 'title');
        let forSale = fBool(f, 'for_sale');
        const licArr = f.track_licenses && f.track_licenses.arrayValue && Array.isArray(f.track_licenses.arrayValue.values)
                         ? f.track_licenses.arrayValue.values : null;
        if (forSale && licArr && licArr.length > 0) {
          const anyEnabled = licArr.some((item) => {
            const lf = item && item.mapValue && item.mapValue.fields ? item.mapValue.fields : null;
            return lf && (!lf.enabled || lf.enabled.booleanValue !== false);
          });
          if (!anyEnabled) forSale = false;
        }
        trackMeta.forSale = forSale;
      }).catch(() => {
        trackMeta.checked = true;
      });
  }

  function clickDelegateButton(attrs) {
    const b = document.createElement('button');
    b.type = 'button';
    b.style.display = 'none';
    for (const [k, v] of Object.entries(attrs)) b.setAttribute(k, v);
    document.body.appendChild(b);
    b.click();
    b.remove();
  }

  function switchToCartTab() {
    const cartBtn = document.getElementById('floating-cart-btn');
    if (cartBtn) {
      cartBtn.click();
      cartActivated = true;
      return true;
    }
    return false;
  }

  function renderNotForSaleCard() {
    const screen = document.getElementById('screen');
    if (!screen) return;
    if (document.getElementById('__mixx-not-for-sale')) return;
    notForSaleRendered = true;
    const artistLabel = trackMeta.artistName || trackMeta.artistHandle || 'the creator';
    const titleLabel = trackMeta.title || 'This track';
    const personKey = trackMeta.authUserId || trackMeta.artistHandle || trackMeta.artistName || '';
    const card = document.createElement('div');
    card.id = '__mixx-not-for-sale';
    const h = document.createElement('h3');
    h.textContent = 'Track is not for sale';
    const p = document.createElement('p');
    p.textContent = '"' + titleLabel + '" by ' + artistLabel + ' is not for sale. DM ' + artistLabel + ' to ask for permission.';
    const actions = document.createElement('div');
    actions.className = 'mixx-nfs-actions';
    if (personKey) {
      const dmBtn = document.createElement('button');
      dmBtn.type = 'button';
      dmBtn.className = 'mixx-dm-btn';
      dmBtn.textContent = 'DM ' + artistLabel + ' to ask for permission';
      dmBtn.addEventListener('click', () => {
        clickDelegateButton({ 'data-message-person': personKey });
      });
      actions.appendChild(dmBtn);
    }
    card.appendChild(h);
    card.appendChild(p);
    if (actions.childNodes.length) card.appendChild(actions);
    screen.insertBefore(card, screen.firstChild);
  }

  function bootPurchaseView() {
    injectStyle();
    showLoader('Loading cart...');
    // Remove desktop-queue-overlay so vibez renders the Select License modal in top-level #info-sheet instead of inside hidden #desktop-player
    const dqo = document.getElementById('desktop-queue-overlay');
    if (dqo) dqo.remove();

    const salePromise = fetchTrackSaleStatus();

    // When user clicks "Add to cart" inside #info-sheet, immediately keep #screen on Cart
    document.addEventListener('click', (ev) => {
      const t = ev.target && ev.target.closest ? ev.target.closest('#confirm-add-cart-btn') : null;
      if (t) {
        setTimeout(() => { switchToCartTab(); }, 60);
      }
    }, true);

    let tries = 0;
    let addTriggerCount = 0;
    let lastAddTriggerAt = 0;
    const timer = setInterval(() => {
      tries++;
      injectStyle();
      const dqo2 = document.getElementById('desktop-queue-overlay');
      if (dqo2) dqo2.remove();

      const cartBtn = document.getElementById('floating-cart-btn');
      const screen = document.getElementById('screen');
      if (!cartBtn || !screen) {
        if (tries > 120) { clearInterval(timer); hideLoader(); }
        return;
      }

      const curUser = (window.vibezFirebase && typeof window.vibezFirebase.getCurrentUser === 'function')
                        ? window.vibezFirebase.getCurrentUser() : null;
      if (mixxSignedIn && !curUser && tries < 40) {
        showLoader('Syncing account...');
        return;
      }
      if (mixxSignedIn && curUser) {
        showLoader('Loading cart...');
      }

      if (!cartActivated) {
        switchToCartTab();
      }

      if (!trackMeta.checked && tries < 24) return;

      if (trackMeta.forSale === false) {
        hideLoader();
        renderNotForSaleCard();
        clearInterval(timer);
        return;
      }

      const slug = (mixxTarget && mixxTarget.slug) ? String(mixxTarget.slug).trim() : '';
      if (!slug) {
        hideLoader();
        clearInterval(timer);
        return;
      }

      const dialog = document.getElementById('info-sheet');
      const toastEl = document.getElementById('toast');
      const toastTxt = toastEl ? (toastEl.textContent || '').toLowerCase() : '';
      if (toastTxt.includes('not currently for sale') || toastTxt.includes('no licenses enabled')) {
        trackMeta.forSale = false;
        hideLoader();
        renderNotForSaleCard();
        clearInterval(timer);
        return;
      }
      if (dialog && dialog.open) {
        licenseModalOpened = true;
        hideLoader();
        clearInterval(timer);
        return;
      }

      const now = Date.now();
      if (!licenseModalOpened && tries >= 5 && addTriggerCount < 4 && (now - lastAddTriggerAt) >= 900) {
        lastAddTriggerAt = now;
        addTriggerCount++;
        clickDelegateButton({ 'data-add-to-cart': slug });
      }
      if (tries > 65) {
        hideLoader();
        clearInterval(timer);
      }
    }, 150);

    // Keep Not-For-Sale card pinned if Cart view re-renders
    const mo = new MutationObserver(() => {
      if (trackMeta.forSale === false && !document.getElementById('__mixx-not-for-sale')) {
        setTimeout(() => {
          if (trackMeta.forSale === false && !document.getElementById('__mixx-not-for-sale'))
            renderNotForSaleCard();
        }, 40);
      }
    });
    const screenEl = document.getElementById('screen');
    if (screenEl) mo.observe(screenEl, { childList: true });
  }

  if (document.readyState === 'loading')
    document.addEventListener('DOMContentLoaded', bootPurchaseView, { once: true });
  else
    bootPurchaseView();
})();
)JS";
        };

        auto opts = juce::WebBrowserComponent::Options {}
                        .withKeepPageLoadedWhenBrowserIsHidden()
                        .withUserScript (buildPurchaseScript());
        web = std::make_unique<PurchaseWebView> (opts);
        addAndMakeVisible (*web);
        juce::ignoreUnused (initialUrl);
        web->goToURL (vibezapi::apiUrl ("/"));
        setSize (580, 620);
    }

    void resized() override
    {
        if (web != nullptr)
            web->setBounds (getLocalBounds());
    }

    void openCreateTab()
    {
        if (web != nullptr)
            web->evaluateJavascript ("(function(){ var b=document.querySelector('button[data-tab=\"New\"]'); if(b) b.click(); else if(!document.querySelector('.new-creation-page, .create-card-grid')) window.location.href=" + juce::JSON::toString (juce::var (vibezapi::apiUrl ("/create")), false) + "; })();");
    }

private:
    class PurchaseWebView final : public juce::WebBrowserComponent
    {
    public:
        using juce::WebBrowserComponent::WebBrowserComponent;
        void newWindowAttemptingToLoad (const juce::String& url) override
        {
            if (url.contains ("vibez.audio") || url.contains ("stripe.com"))
                goToURL (url);
            else
                juce::URL (url).launchInDefaultBrowser();
        }
    };
    std::unique_ptr<PurchaseWebView> web;
};

class VibezPurchaseWindow final : public juce::DocumentWindow
{
public:
    static void open (const juce::String& url, const juce::String& slug, const juce::String& trackTitle,
                      const juce::String& trackArtist, std::function<void()> onClosed = {})
    {
        auto& inst = singleton();
        const auto winTitle = trackTitle.isNotEmpty()
                                  ? (juce::String::fromUTF8 ("Cart: ") + trackTitle + juce::String::fromUTF8 (" \xe2\x80\x94 vibez"))
                                  : juce::String::fromUTF8 ("Cart \xe2\x80\x94 vibez");
        if (inst != nullptr && inst->isVisible())
        {
            inst->setName (winTitle);
            inst->onClosedCb = std::move (onClosed);
            inst->setContentOwned (new VibezPurchaseWebPanel (url, slug, trackTitle, trackArtist), true);
            inst->toFront (true);
            return;
        }
        inst = std::make_unique<VibezPurchaseWindow> (url, slug, trackTitle, trackArtist, winTitle, std::move (onClosed));
    }

    VibezPurchaseWindow (const juce::String& url, const juce::String& slug, const juce::String& trackTitle,
                         const juce::String& trackArtist, const juce::String& title, std::function<void()> onClosed)
        : juce::DocumentWindow (title, juce::Colour (0xffdef9e7),
                                DocumentWindow::closeButton | DocumentWindow::minimiseButton),
          onClosedCb (std::move (onClosed))
    {
        setUsingNativeTitleBar (true);
        getProperties().set ("lynxOwnKeys", true);
        setContentOwned (new VibezPurchaseWebPanel (url, slug, trackTitle, trackArtist), true);
        setResizable (true, false);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
        keepAboveMainWindow (*this);
        toFront (true);
    }

    void closeButtonPressed() override
    {
        auto cb = std::move (onClosedCb);
        clearContentComponent();
        setVisible (false);
        if (cb)
            cb();
    }

private:
    static std::unique_ptr<VibezPurchaseWindow>& singleton()
    {
        static std::unique_ptr<VibezPurchaseWindow> w;
        return w;
    }
    std::function<void()> onClosedCb;
};
#endif

} // namespace mixx
