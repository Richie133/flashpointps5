// Flashpoint PS5 - the app's link to its background service.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "fp/backend.hpp"

#include "core/save_file.hpp"
#include "fp/http.hpp"
#include "platform/ps5/system.hpp"

#include "../../payload/src/version.h" // the service this app carries

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <utility>

namespace hui::fp
{

namespace
{

const std::string &str(const JsonValue &value, std::string_view key)
{
    return value[key].as_string();
}

long long num(const JsonValue &value, std::string_view key)
{
    return static_cast<long long>(value[key].as_number(0.0));
}

bool flag(const JsonValue &value, std::string_view key)
{
    const JsonValue &v = value[key];
    if (v.is_bool())
        return v.as_bool();
    if (v.is_number())
        return v.as_number() != 0.0;
    return v.is_string() && v.as_string() == "true";
}

std::string joined(const JsonValue &value, std::string_view key)
{
    const JsonValue &v = value[key];
    if (v.is_string())
        return v.as_string();
    std::string out;
    for (const JsonValue &item : v.items())
    {
        if (!out.empty())
            out += ", ";
        out += item.as_string();
    }
    return out;
}

std::vector<Job> parse_jobs(const JsonValue &array)
{
    std::vector<Job> jobs;
    for (const JsonValue &item : array.items())
    {
        Job job;
        job.game_id = str(item, "gameId");
        job.title = str(item, "title");
        job.state = str(item, "state");
        job.done = num(item, "done");
        job.total = num(item, "total");
        job.error = str(item, "error");
        jobs.push_back(std::move(job));
    }
    return jobs;
}

} // namespace

bool push_to_loader(int port, const std::string &data)
{
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return false;
    timeval timeout{};
    timeout.tv_sec = 5;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
#ifdef SO_NOSIGPIPE
    const int on = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
#endif
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(static_cast<std::uint16_t>(port));
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bool sent = connect(fd, reinterpret_cast<const sockaddr *>(&address), sizeof(address)) == 0;
    std::size_t done = 0;
    while (sent && done < data.size())
    {
        const ssize_t n = ::send(fd, data.data() + done, data.size() - done, 0);
        if (n <= 0)
            sent = false;
        else
            done += static_cast<std::size_t>(n);
    }
    close(fd);
    return sent;
}

Backend::Backend(std::string payload_path, int service_port)
    : payload_path_(std::move(payload_path)), port_(service_port)
{
}

Backend::~Backend() = default;

Link Backend::link() const
{
    std::lock_guard<std::mutex> lock(mutex_);
    return link_;
}

void Backend::set_link(Link link)
{
    std::lock_guard<std::mutex> lock(mutex_);
    link_ = link;
}

void Backend::post(std::function<void()> fn)
{
    std::lock_guard<std::mutex> lock(mutex_);
    done_.push_back(std::move(fn));
}

void Backend::pump()
{
    std::vector<std::function<void()>> ready;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ready.swap(done_);
    }
    for (auto &fn : ready)
        fn();
}

bool Backend::fetch_json(const std::string &method, const std::string &target, JsonValue *out,
                         long long * /*total*/, int timeout_ms) const
{
    auto transport = make_loopback_transport(port_);
    Request request;
    request.method = method;
    request.target = target;
    request.timeout_ms = timeout_ms;
    const Reply reply = transport->send(request);
    if (reply.status < 200 || reply.status >= 500)
        return false;
    return parse_json(reply.body, *out);
}

bool Backend::get_bytes(const std::string &target, std::string *body, int timeout_ms) const
{
    auto transport = make_loopback_transport(port_);
    Request request;
    request.method = "GET";
    request.target = target;
    request.timeout_ms = timeout_ms;
    Reply reply = transport->send(request);
    if (reply.status != 200)
        return false;
    *body = std::move(reply.body);
    return true;
}

void Backend::connect()
{
    set_link(Link::connecting);
    worker_.queue([this] { connect_job(); });
}

void Backend::connect_job()
{
    JsonValue cfg;
    bool up = fetch_json("GET", "/api/config", &cfg, nullptr, 1500);
    if (up && str(cfg, "version") != FPPS5_VERSION)
    {
        // A service from another version of the app is still running (it
        // stays up until the console restarts): swap in the one we carry, or
        // its fixes never arrive.
        sys::log("[FP] service %s is running, the app carries %s: replacing it", str(cfg, "version").c_str(),
                 FPPS5_VERSION);
        set_link(Link::starting);
        JsonValue ignored;
        fetch_json("GET", "/api/quit", &ignored, nullptr, 2000);
        for (int i = 0; i < 20 && up; ++i)
        {
            sys::sleep_us(250000);
            up = fetch_json("GET", "/api/config", &cfg, nullptr, 500);
        }
        if (up) // it wouldn't stop: better the old one than none
            sys::log("[FP] the old service didn't stop; using it");
        else
            sys::sleep_us(500000); // its ports close as it exits
    }
    if (!up)
    {
        std::string elf;
        // read_file's default cap is 4 MiB; the service is allowed far more
        if (!save::read_file(payload_path_, &elf, 64u << 20) || elf.size() < 64)
        {
            sys::log("[FP] service ELF unreadable: %s (%zu bytes read)", payload_path_.c_str(), elf.size());
            set_link(Link::no_payload);
            return;
        }
        if (!push_to_loader(kLoaderPort, elf))
        {
            sys::log("[FP] no ELF loader on port %d", kLoaderPort);
            set_link(Link::no_loader);
            return;
        }
        sys::log("[FP] service sent to the ELF loader (%zu bytes)", elf.size());
        set_link(Link::starting);
        for (int i = 0; i < 40 && !up; ++i)
        {
            sys::sleep_us(500000);
            up = fetch_json("GET", "/api/config", &cfg, nullptr, 1000);
        }
        if (!up)
        {
            set_link(Link::failed);
            return;
        }
    }
    ServiceInfo info;
    info.version = str(cfg, "version");
    info.flashpoint_path = str(cfg, "flashpointPath");
    info.run_path = str(cfg, "runPath");
    info.lan_ip = str(cfg, "lanIp");
    info.ruffle_title = str(cfg, "ruffleTitleId");
    info.db_open = flag(cfg, "dbOpen");
    info.game_count = num(cfg, "gameCount");
    info.ruffle_direct = flag(cfg, "ruffleDirect");
    info.ui_port = static_cast<int>(num(cfg, "uiPort"));
    post([this, info] {
        info_ = info;
        set_link(Link::ready);
    });
}

void Backend::refresh_info(std::function<void()> done)
{
    worker_.queue([this, done = std::move(done)] {
        connect_job();
        post(done);
    });
}

void Backend::search(const SearchQuery &query, std::function<void(SearchResult)> done)
{
    std::string target = "/api/search?fields=id,title,developer,publisher,platform,library,installed";
    if (!query.text.empty())
        target += "&smartSearch=" + url_encode(query.text);
    if (!query.library.empty())
        target += "&library=" + url_encode(query.library);
    if (query.ps5_only)
        target += "&ps5=true";
    if (!query.platform.empty())
        target += "&platform=" + url_encode(query.platform);
    if (!query.tag.empty())
        target += "&tags=" + url_encode(query.tag);
    if (!query.source.empty())
        target += "&source=" + url_encode(query.source);
    if (query.most_played)
        target += "&played=true&sort=playCounter&dir=desc";
    else if (query.played)
        target += "&played=true&sort=lastPlayed&dir=desc";
    else
        target += "&sort=" + url_encode(query.sort) + (query.desc ? "&dir=desc" : "&dir=asc");
    if (query.sort == "random")
        target += "&seed=" + std::to_string(query.seed);
    if (query.installed)
        target += "&installed=true";
    target += std::string(query.show_extreme ? "&filter=false" : "&filter=true") +
              "&envelope=1&limit=" + std::to_string(query.limit) + "&offset=" + std::to_string(query.offset);
    worker_.queue([this, target, live = query.live, token = query.token, done = std::move(done)] {
        SearchResult result;
        if (live && live->load(std::memory_order_relaxed) != token)
        {
            // nobody wants this page any more: don't keep the service (and
            // the searches queued behind it) busy with it
            post([done, result] { done(result); });
            return;
        }
        JsonValue root;
        if (fetch_json("GET", target, &root, nullptr, 15000) && root["results"].is_array())
        {
            result.ok = true;
            result.total = num(root, "total");
            for (const JsonValue &item : root["results"].items())
            {
                Game g;
                g.id = str(item, "id");
                g.title = str(item, "title");
                g.developer = str(item, "developer");
                if (g.developer.empty())
                    g.developer = str(item, "publisher");
                g.platform = str(item, "platform");
                g.library = str(item, "library");
                g.installed = flag(item, "installed");
                result.games.push_back(std::move(g));
            }
        }
        post([done, result] { done(result); });
    });
}

void Backend::game(const std::string &id, std::function<void(GameDetail)> done)
{
    worker_.queue([this, id, done = std::move(done)] {
        GameDetail d;
        JsonValue root;
        if (fetch_json("GET", "/api/game?id=" + url_encode(id), &root) && root["game"].is_object())
        {
            const JsonValue &g = root["game"];
            d.ok = true;
            d.id = str(g, "id");
            d.title = str(g, "title");
            d.developer = str(g, "developer");
            d.publisher = str(g, "publisher");
            d.platform = str(g, "platform");
            d.library = str(g, "library");
            d.description = str(g, "originalDescription");
            d.notes = str(g, "notes");
            d.tags = joined(g, "tags");
            d.release_date = str(g, "releaseDate");
            d.series = str(g, "series");
            d.play_mode = str(g, "playMode");
            d.status = str(g, "status");
            d.source = str(g, "source");
            d.date_added = str(g, "dateAdded");
            d.language = str(g, "language");
            d.alternate_titles = str(g, "alternateTitles");
            d.last_played = str(g, "lastPlayed");
            d.installed = flag(g, "installed");
            d.zipped = flag(g, "zipped");
            for (const JsonValue &data : g["gameData"].items())
            {
                if (flag(data, "active") || d.size == 0)
                    d.size = num(data, "size");
            }
            for (const JsonValue &a : g["addApps"].items())
            {
                AddApp app;
                app.id = str(a, "id");
                app.name = str(a, "name");
                app.application_path = str(a, "applicationPath");
                if (app.application_path != ":extras:")
                    d.add_apps.push_back(std::move(app));
            }
            const JsonValue &p = root["play"];
            d.kind = str(p, "kind");
            d.playable = flag(p, "playable");
            d.reason = str(p, "reason");
            d.ruffle_mode = str(p, "ruffleMode");
        }
        post([done, d] { done(d); });
    });
}

void Backend::play(const std::string &id, const std::string &add_app,
                   std::function<void(PlayReply)> done)
{
    std::string target = "/api/play?id=" + url_encode(id);
    if (!add_app.empty())
        target += "&addApp=" + url_encode(add_app);
    poll_worker_.queue([this, target, done = std::move(done)] {
        PlayReply r;
        JsonValue root;
        if (!fetch_json("POST", target, &root, nullptr, 20000))
        {
            r.status = "offline";
            r.message = "The Flashpoint service didn't answer.";
        }
        else
        {
            r.status = str(root, "status");
            r.message = str(root, "message");
            r.url = str(root, "url");
            r.jobs = parse_jobs(root["jobs"]);
        }
        post([done, r] { done(r); });
    });
}

void Backend::jobs(std::function<void(std::vector<Job>)> done)
{
    poll_worker_.queue([this, done = std::move(done)] {
        JsonValue root;
        std::vector<Job> jobs;
        if (fetch_json("GET", "/api/jobs", &root, nullptr, 2000))
            jobs = parse_jobs(root);
        post([done, jobs] { done(jobs); });
    });
}

void Backend::stats(std::function<void(Stats)> done)
{
    worker_.queue([this, done = std::move(done)] {
        Stats s;
        JsonValue root;
        if (fetch_json("GET", "/api/stats", &root, nullptr, 15000))
        {
            s.ok = true;
            for (const JsonValue &row : root["libraryTotals"].items())
            {
                const std::string &lib = str(row, "name");
                const long long count = num(row, "count");
                if (lib == "arcade")
                    s.arcade = count;
                else if (lib == "theatre")
                    s.theatre = count;
            }
            for (const JsonValue &row : root["platformTotals"].items())
            {
                if (!str(row, "name").empty())
                    s.platforms.emplace_back(str(row, "name"), num(row, "count"));
            }
            for (const JsonValue &row : root["libraryPlatformTotals"].items())
            {
                if (!str(row, "name").empty())
                    s.library_platforms[str(row, "library")].emplace_back(str(row, "name"), num(row, "count"));
            }
        }
        post([done, s] { done(s); });
    });
}

void Backend::sync(bool start, std::function<void(SyncStatus)> done)
{
    poll_worker_.queue([this, start, done = std::move(done)] {
        SyncStatus s;
        JsonValue root;
        if (fetch_json(start ? "POST" : "GET", "/api/sync", &root, nullptr, 4000))
        {
            s.ok = true;
            s.state = str(root, "state");
            s.running = flag(root, "running");
            s.done = num(root, "done");
            s.total = num(root, "total");
            s.message = str(root, "message");
            s.source = str(root, "source");
            s.synced_at = num(root, "syncedAt");
            s.entries = num(root, "entries");
        }
        post([done, s] { done(s); });
    });
}

void Backend::web_sources(std::function<void(std::vector<WebSource>)> done)
{
    worker_.queue([this, done = std::move(done)] {
        std::vector<WebSource> sources;
        JsonValue root;
        if (fetch_json("GET", "/api/web/sources", &root))
        {
            for (const JsonValue &s : root["sources"].items())
            {
                WebSource src;
                src.id = str(s, "id");
                src.name = str(s, "name");
                src.home = str(s, "home");
                src.search = flag(s, "search");
                for (const JsonValue &l : s["lists"].items())
                    src.lists.push_back(WebList{str(l, "id"), str(l, "name")});
                sources.push_back(std::move(src));
            }
        }
        post([done, sources] { done(sources); });
    });
}

void Backend::web_list(const std::string &source, const std::string &list, const std::string &query, int page,
                       bool adult, std::function<void(WebPage)> done)
{
    std::string target = "/api/web/list?source=" + url_encode(source) + "&list=" + url_encode(list) +
                         "&page=" + std::to_string(page) + (adult ? "&adult=1" : "&adult=0");
    if (!query.empty())
        target += "&q=" + url_encode(query);
    worker_.queue([this, target, done = std::move(done)] {
        WebPage p;
        JsonValue root;
        if (fetch_json("GET", target, &root, nullptr, 30000))
        {
            p.ok = !root["error"].is_string();
            p.error = str(root, "error");
            p.more = flag(root, "more");
            p.next = static_cast<int>(num(root, "next"));
            p.hidden = static_cast<int>(num(root, "hidden"));
            for (const JsonValue &i : root["items"].items())
                p.items.push_back(WebItem{str(i, "title"), str(i, "page"), str(i, "swf"), str(i, "thumb"),
                                          flag(i, "adult")});
        }
        else
        {
            p.error = "The Flashpoint service didn't answer.";
        }
        post([done, p] { done(p); });
    });
}

void Backend::web_play(const std::string &url, const std::string &title, const std::string &source,
                       std::function<void(PlayReply)> done)
{
    const std::string target = "/api/web/play?url=" + url_encode(url) + "&title=" + url_encode(title) +
                               "&source=" + url_encode(source);
    poll_worker_.queue([this, target, done = std::move(done)] {
        PlayReply r;
        JsonValue root;
        if (!fetch_json("POST", target, &root, nullptr, 20000))
        {
            r.status = "offline";
            r.message = "The Flashpoint service didn't answer.";
        }
        else
        {
            r.status = str(root, "status");
            r.message = str(root, "message");
            if (r.status == "pending")
            {
                Job job;
                job.title = str(root, "title");
                job.state = str(root, "stage");
                job.done = num(root, "done");
                job.total = num(root, "total");
                r.jobs.push_back(job);
                r.message = job.state;
            }
        }
        post([done, r] { done(r); });
    });
}

void Backend::log(std::function<void(std::string)> done)
{
    poll_worker_.queue([this, done = std::move(done)] {
        std::string text;
        if (!get_bytes("/api/log", &text, 3000))
            text = "The Flashpoint service didn't answer.";
        post([done, text] { done(text); });
    });
}

namespace
{
std::string json_quote(const std::string &s)
{
    std::string out = "\"";
    for (unsigned char c : s)
    {
        if (c == '"' || c == '\\')
            out += '\\', out += static_cast<char>(c);
        else if (c < 0x20)
        {
            char b[8];
            std::snprintf(b, sizeof b, "\\u%04x", c);
            out += b;
        }
        else
            out += static_cast<char>(c);
    }
    return out + "\"";
}
} // namespace

void Backend::profile(std::function<void(Profile)> done)
{
    worker_.queue([this, done = std::move(done)] {
        Profile p;
        JsonValue root;
        if (fetch_json("GET", "/api/profile", &root, nullptr, 6000) && root["profile"].is_object())
        {
            const JsonValue &pr = root["profile"];
            p.ok = true;
            p.name = str(pr, "name");
            p.bio = str(pr, "bio");
            const JsonValue &layout = pr["layout"];
            p.style = static_cast<int>(num(layout, "style"));
            p.color = static_cast<int>(num(layout, "color"));
            p.modules = str(layout, "modules");
            p.avatar = flag(root["avatar"], "present");
            p.avatar_version = num(root["avatar"], "version");
            p.uploads = static_cast<int>(num(root, "uploads"));
            for (const JsonValue &r : root["ratings"].items())
                p.ratings.push_back({str(r, "key"), str(r, "title"), str(r, "source"), static_cast<int>(num(r, "stars"))});
        }
        post([done, p] { done(p); });
    });
}

void Backend::save_profile(const Profile &p, std::function<void(bool)> done)
{
    const std::string body = "{\"name\":" + json_quote(p.name) + ",\"bio\":" + json_quote(p.bio) +
                             ",\"layout\":{\"style\":" + std::to_string(p.style) +
                             ",\"color\":" + std::to_string(p.color) + ",\"modules\":" + json_quote(p.modules) + "}}";
    worker_.queue([this, body, done = std::move(done)] {
        auto transport = make_loopback_transport(port_);
        Request request;
        request.method = "POST";
        request.target = "/api/profile";
        request.headers.push_back({"Content-Type", "application/json"});
        request.body = body;
        request.timeout_ms = 6000;
        const bool ok = transport->send(request).status == 200;
        post([done, ok] { done(ok); });
    });
}

void Backend::rate(const std::string &key, const std::string &title, const std::string &source, int stars,
                   std::function<void(bool)> done)
{
    const std::string target = "/api/rate?key=" + url_encode(key) + "&title=" + url_encode(title) +
                               "&source=" + url_encode(source) + "&stars=" + std::to_string(stars);
    worker_.queue([this, target, done = std::move(done)] {
        JsonValue root;
        const bool ok = fetch_json("POST", target, &root, nullptr, 6000) && flag(root, "ok");
        post([done, ok] { done(ok); });
    });
}

void Backend::stop_service(std::function<void(bool)> done)
{
    worker_.queue([this, done = std::move(done)] {
        JsonValue root;
        const bool ok = fetch_json("GET", "/api/quit", &root, nullptr, 2000);
        if (ok)
            set_link(Link::connecting);
        post([done, ok] { done(ok); });
    });
}

} // namespace hui::fp
