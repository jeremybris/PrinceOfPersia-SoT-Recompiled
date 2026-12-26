#include "mods.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstring>
#include <fstream>
#include <future>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>

#include "core/log.h"
#include "gpu/stb/stb_image.h"  // its zlib reader (the runtime's gpu/png.cpp holds the code)
#include "kernel/kernel.h"

namespace fs = std::filesystem;

namespace mods {
std::string g_enabled = "Sands of Time Essential Fixes.jtmod";  // on until the settings file says otherwise

namespace {
constexpr uint32_t kReadAhead = 4 << 20;  // more than one of its blocks
constexpr char kGame[] = "SoT";
constexpr uint32_t kMagic = 0xEEFFC099;  // in every record of an archive entry: size, this, key, data
constexpr uint32_t kPiece = 0x20000;     // the archive's entries are packed in pieces of this size
constexpr uint32_t kSector = 0x800;
constexpr uint32_t kMostEntry = 256u << 20;  // more than any entry unpacks to
using Bytes = std::vector<uint8_t>;

std::string Utf8(const fs::path& p) {
    auto s = p.u8string();
    return std::string(s.begin(), s.end());
}
uint32_t U32(const uint8_t* p) { uint32_t v; std::memcpy(&v, p, 4); return v; }
void Put32(Bytes& b, uint32_t v) { b.insert(b.end(), reinterpret_cast<uint8_t*>(&v), reinterpret_cast<uint8_t*>(&v) + 4); }

// what is wrong with a mod, in words the menu shows
struct Bad { std::string why; };

struct Reader {
    const uint8_t* p;
    size_t left;
    const uint8_t* Take(size_t n) {
        if (n > left) throw Bad{"The file is damaged or incomplete."};
        const uint8_t* at = p;
        p += n;
        left -= n;
        return at;
    }
    uint32_t U() { return U32(Take(4)); }
    std::string Str() {
        const uint32_t n = U();
        return std::string(reinterpret_cast<const char*>(Take(n)), n);
    }
};

// ---- a mod file

struct Splice { uint32_t from, to; std::vector<uint32_t> blobs; };  // records [from, to) become these blobs
struct Change { uint32_t key, records; std::vector<Splice> splices; };
struct Mod {
    std::string file, game, name, author, version, about;
    std::vector<Bytes> blobs;  // each one a whole record
    std::vector<Change> changes;
    std::string problem;       // why it can't be used; empty: it can
};

void Head(Reader& r, Mod& m, uint32_t& format) {
    if (std::memcmp(r.Take(8), "JADEJTM1", 8)) throw Bad{"This is not a mod file."};
    format = r.U();
    r.U();
    m.game = r.Str();
    r.Str();       // the archive's name
    r.Take(8);     // its size and
    r.Take(32);    // SHA-256: the PC version's, never the Xbox disc's
    m.name = r.Str();
    m.author = r.Str();
    m.version = r.Str();
    m.about = r.Str();
}

Bytes Blob(Reader& r) {
    const uint8_t packed = *r.Take(1);
    const uint32_t size = r.U(), stored = r.U();
    const uint8_t* at = r.Take(stored);
    if (packed > 1 || size > kMostEntry || size < 12) throw Bad{"The file is damaged or incomplete."};
    if (!packed) return Bytes(at, at + stored);
    Bytes out(size);
    if (stbi_zlib_decode_buffer(reinterpret_cast<char*>(out.data()), int(size), reinterpret_cast<const char*>(at), int(stored)) != int(size))
        throw Bad{"The file is damaged or incomplete."};
    return out;
}

void Body(Reader& r, Mod& m, uint32_t format) {
    static const Bad unknown{"It adds new parts to the game in a way this version can't use yet."};
    r.Str();  // the date
    r.Str();  // the program that made it
    r.Str();  // a picture
    if (format != 3 && format != 4 && format != 8 && format != 9) throw unknown;
    r.Take(size_t(r.U()) * 4);  // the keys that are new to the game
    if (format >= 4)
        for (uint32_t n = r.U(); n; n--) m.blobs.push_back(Blob(r));
    for (uint32_t n = r.U(); n; n--) {
        Change c;
        c.key = r.U();
        if (*r.Take(1) != 1) throw unknown;  // 1: records replaced; others: a new entry, one taken out
        c.records = r.U();
        r.Take(32);  // the PC entry's SHA-256
        for (uint32_t k = r.U(); k; k--) {
            Splice s;
            s.from = r.U();
            s.to = r.U();
            for (uint32_t i = r.U(); i; i--) {
                if (format >= 4) {
                    s.blobs.push_back(r.U());
                } else {
                    const uint32_t size = r.U();
                    const uint8_t* at = r.Take(size);
                    s.blobs.push_back(uint32_t(m.blobs.size()));
                    m.blobs.emplace_back(at, at + size);
                }
                if (s.blobs.back() >= m.blobs.size()) throw Bad{"The file is damaged or incomplete."};
            }
            if (s.from > s.to || s.to > c.records) throw Bad{"The file is damaged or incomplete."};
            c.splices.push_back(std::move(s));
        }
        m.changes.push_back(std::move(c));
    }
    // later formats' extra parts come here, before the closing mark
    if (r.left != 40 || std::memcmp(r.p, "JTMHASH1", 8)) throw unknown;
    for (const Bytes& b : m.blobs)
        if (b.size() < 12 || U32(b.data() + 4) != kMagic || U32(b.data()) != b.size() - 12)
            throw Bad{"The file is damaged or incomplete."};
}

std::shared_ptr<const Mod> Load(const fs::path& path) {
    auto m = std::make_shared<Mod>();
    m->file = Utf8(path.filename());
    m->name = Utf8(path.stem());
    try {
        std::ifstream f(path, std::ios::binary);
        // the start first: other games' mods can be large, and only their game's name is needed
        Bytes d(0x10000);
        f.read(reinterpret_cast<char*>(d.data()), std::streamsize(d.size()));
        d.resize(size_t(f.gcount()));
        uint32_t format = 0;
        {
            Reader r{d.data(), d.size()};
            Mod head;
            Head(r, head, format);
            head.file = m->file;
            if (head.name.empty()) head.name = m->name;
            *m = std::move(head);
        }
        if (m->game != kGame) return m;
        f.clear();
        std::error_code ec;
        const uint64_t size = fs::file_size(path, ec);
        if (ec || size > 1u << 30) throw Bad{"The file can't be read."};
        d.resize(size_t(size));
        f.seekg(0);
        if (!f.read(reinterpret_cast<char*>(d.data()), std::streamsize(d.size()))) throw Bad{"The file can't be read."};
        Reader r{d.data(), d.size()};
        Mod again;
        Head(r, again, format);
        Body(r, *m, format);
    } catch (const Bad& b) {
        m->problem = b.why;
        m->blobs.clear();
        m->changes.clear();
    }
    return m;
}

// ---- LZO1X, the archive's packing

bool Unpack(const uint8_t* s, size_t n, uint8_t* out, size_t size) {
    size_t i = 0, o = 0;
    bool ok = true;
    uint32_t last = 0;  // literals the last step copied, 4 for a long run
    auto byte = [&]() -> uint32_t { return i < n ? s[i++] : (ok = false, 1u); };
    auto lits = [&](size_t k) {
        if (k > n - i || k > size - o) { ok = false; return; }
        std::memcpy(out + o, s + i, k);
        i += k;
        o += k;
    };
    auto copy = [&](size_t back, size_t k) {
        if (!back || back > o || k > size - o) { ok = false; return; }
        for (; k; k--, o++) out[o] = out[o - back];
    };
    auto more = [&](size_t v) {
        uint32_t b;
        while (!(b = byte())) if ((v += 255) > size) { ok = false; break; }
        return v + b;
    };
    if (n && s[0] > 17) {
        const uint32_t k = s[i++] - 17u;
        lits(k);
        last = std::min(k, 4u);
    }
    while (ok) {
        const uint32_t t = byte();
        uint32_t next;
        if (t < 16) {
            if (!last) {
                lits(t ? t + 3 : more(18));
                last = 4;
                continue;
            }
            const uint32_t h = byte();
            if (last == 4) copy(2049 + (t >> 2) + (h << 2), 3);
            else copy(1 + (t >> 2) + (h << 2), 2);
            next = t & 3;
        } else if (t >= 64) {
            copy(1 + (t >> 2 & 7) + (size_t(byte()) << 3), (t >> 5) + 1);
            next = t & 3;
        } else {
            const uint32_t mask = t >= 32 ? 31 : 7;
            const size_t k = t & mask ? (t & mask) + 2 : more(mask + 2);
            uint32_t v = byte();
            v |= byte() << 8;
            if (t >= 32) {
                copy(1 + (v >> 2), k);
            } else {
                const size_t back = (size_t(t & 8) << 11) + (v >> 2);
                if (!back) return ok && o == size;  // the end mark
                copy(back + 0x4000, k);
            }
            next = v & 3;
        }
        lits(next);
        last = next;
    }
    return false;
}

Bytes Pack(const uint8_t* s, size_t n) {
    Bytes out;
    out.reserve(n + n / 16 + 64);
    constexpr uint32_t kNone = ~0u;
    std::vector<uint32_t> first(1 << 14, kNone), before(n, kNone);
    auto hash = [&](size_t i) { return (U32(s + i) * 0x9E3779B1u) >> 18; };
    auto zeros = [&](size_t v) {
        for (; v > 255; v -= 255) out.push_back(0);
        out.push_back(uint8_t(v));
    };
    size_t from = 0;  // literals waiting
    auto flush = [&](size_t to) {
        const size_t k = to - from;
        if (!k) return;
        if (out.empty() && k <= 238) out.push_back(uint8_t(17 + k));
        else if (k <= 3) out[out.size() - 2] |= uint8_t(k);
        else if (k <= 18) out.push_back(uint8_t(k - 3));
        else { out.push_back(0); zeros(k - 18); }
        out.insert(out.end(), s + from, s + to);
        from = to;
    };
    size_t i = 0;
    while (i + 4 <= n) {
        const uint32_t h = hash(i);
        size_t best = 0, back = 0;
        if (i >= 4) {  // the first four bytes are always literals
            int tries = 48;
            for (uint32_t c = first[h]; c != kNone && i - c <= 0xBFFF && tries--; c = before[c]) {
                if (best && (i + best >= n || s[c + best] != s[i + best])) continue;
                size_t k = 0;
                while (i + k < n && s[c + k] == s[i + k]) k++;
                if (k >= 4 && k > best) { best = k; back = i - c; }
            }
        }
        if (!best) {
            before[i] = first[h];
            first[h] = uint32_t(i++);
            continue;
        }
        flush(i);
        if (best <= 8 && back <= 0x800) {
            out.push_back(uint8_t((best - 1) << 5 | ((back - 1) & 7) << 2));
            out.push_back(uint8_t((back - 1) >> 3));
        } else {
            const bool near = back <= 0x4000;
            const size_t d = near ? back - 1 : back - 0x4000, most = near ? 33 : 9;
            const uint8_t mark = near ? 32 : uint8_t(16 | (d >> 11 & 8));
            if (best <= most) out.push_back(uint8_t(mark | (best - 2)));
            else { out.push_back(mark); zeros(best - most); }
            out.push_back(uint8_t(d << 2));
            out.push_back(uint8_t(d >> 6));
        }
        for (const size_t to = i + best; i < to; i++)
            if (i + 4 <= n) {
                const uint32_t at = hash(i);
                before[i] = first[at];
                first[at] = uint32_t(i);
            }
        from = i;
    }
    flush(n);
    out.insert(out.end(), {17, 0, 0});
    return out;
}

// ---- the archive

struct Archive {
    std::string path;
    uint64_t size = 0;
    std::unordered_map<uint32_t, std::pair<uint32_t, uint32_t>> at;  // key: the entry's place, and where that is written

    explicit Archive(const std::string& p) : path(p), size(kernel::GameFileSize(p)) {
        uint8_t h[0x44];
        if (kernel::ReadGameFileAt(path, 0, h, sizeof h) != sizeof h || std::memcmp(h, "BIG", 4)) return;
        const uint32_t count = U32(h + 0x2c), table = U32(h + 0x34);
        if (!count || count > 100000 || U32(h + 0x38) != ~0u) return;  // one table is all this archive has
        Bytes t(size_t(count) * 8);
        if (kernel::ReadGameFileAt(path, table, t.data(), uint32_t(t.size())) != t.size()) return;
        for (uint32_t i = 0; i < count; i++)
            if (const uint32_t key = U32(&t[i * 8 + 4]); key != ~0u) at[key] = {U32(&t[i * 8]), table + i * 8};
    }
    bool Entry(uint32_t key, Bytes& out) const {
        auto it = at.find(key);
        uint8_t h[4];
        if (it == at.end() || kernel::ReadGameFileAt(path, it->second.first, h, 4) != 4) return false;
        Bytes d(U32(h));
        if (d.size() > size || kernel::ReadGameFileAt(path, it->second.first + 4ull, d.data(), uint32_t(d.size())) != d.size()) return false;
        out.clear();
        for (size_t p = 0; p + 8 <= d.size();) {
            const uint32_t whole = U32(&d[p]), packed = U32(&d[p + 4]);
            p += 8;
            if (!whole) return true;
            if (whole > kPiece || packed > d.size() - p) return false;
            const size_t o = out.size();
            out.resize(o + whole);
            if (whole == packed) std::memcpy(&out[o], &d[p], whole);
            else if (!Unpack(&d[p], packed, &out[o], whole)) return false;
            p += packed;
        }
        return false;
    }
};

// an entry as the archive holds it: its size, the packed pieces, an end mark, to the end of a sector
Bytes Packed(const Bytes& entry) {
    Bytes out(4);
    for (size_t p = 0; p < entry.size(); p += kPiece) {
        const uint32_t whole = uint32_t(std::min<size_t>(kPiece, entry.size() - p));
        Bytes z = Pack(&entry[p], whole);
        const bool stored = z.size() >= whole;
        Put32(out, whole);
        Put32(out, stored ? whole : uint32_t(z.size()));
        if (stored) out.insert(out.end(), &entry[p], &entry[p] + whole);
        else out.insert(out.end(), z.begin(), z.end());
    }
    Put32(out, 0);
    Put32(out, 0);
    out.resize((out.size() + kSector - 1) / kSector * kSector);
    const uint32_t n = uint32_t(out.size() - 4);
    std::memcpy(out.data(), &n, 4);
    return out;
}

using Problems = std::map<std::string, std::string>;  // by file name
using List = std::vector<std::shared_ptr<const Mod>>;

// a mod is used whole or not at all, and the first of two that change the same records wins: takes out of mods those
// that can't be used, saying why. entries: the ones the rest change, unpacked, and where each record begins in them
struct Entry { Bytes data; std::vector<uint32_t> starts; };
void Check(const Archive& a, List& mods, Problems& bad, std::map<uint32_t, Entry>& entries) {
    struct Used { uint32_t from, to; std::string name; };
    std::map<uint32_t, std::vector<Used>> used;
    std::erase_if(mods, [&](const std::shared_ptr<const Mod>& m) {
        std::map<uint32_t, std::vector<Used>> mine;
        auto no = [&](std::string why) { bad[m->file] = std::move(why); return true; };
        for (const Change& c : m->changes) {
            auto [it, fresh] = entries.try_emplace(c.key);
            Entry& e = it->second;
            if (fresh && a.Entry(c.key, e.data)) {
                size_t p = 0;
                while (p + 12 <= e.data.size() && U32(&e.data[p + 4]) == kMagic && U32(&e.data[p]) <= e.data.size() - p - 12) {
                    e.starts.push_back(uint32_t(p));
                    p += 12 + size_t(U32(&e.data[p]));
                }
                if (p != e.data.size()) e.starts.clear();
            }
            // the mod was made from the PC game: the Xbox game's entry must be laid out alike
            if (e.starts.size() != c.records) return no("It was made for the PC version, and the Xbox game differs where it makes its changes.");
            for (const Splice& s : c.splices) {
                if (s.to - s.from == s.blobs.size())
                    for (uint32_t i = s.from; i < s.to; i++)
                        if (U32(&e.data[e.starts[i] + 8]) != U32(&m->blobs[s.blobs[i - s.from]][8]))
                            return no("It was made for the PC version, and the Xbox game differs where it makes its changes.");
                for (const Used& u : used[c.key])
                    if ((s.from < u.to && u.from < s.to) || (s.from == u.from && (s.from == s.to || u.from == u.to)))
                        return no("It changes the same part of the game as \"" + u.name + "\". Turn one of them off.");
                for (const Used& u : mine[c.key])
                    if (s.from < u.to && u.from < s.to) return no("The file is damaged or incomplete.");
                mine[c.key].push_back({s.from, s.to, m->name});
            }
        }
        for (auto& [key, u] : mine) used[key].insert(used[key].end(), u.begin(), u.end());
        return false;
    });
}

std::shared_ptr<const kernel::FileOverlay> Build(const std::string& path, List mods, Problems& bad) {
    const Archive a(path);
    if (a.at.empty()) {
        for (auto& m : mods) bad[m->file] = "The game's archive can't be read.";
        return nullptr;
    }
    std::map<uint32_t, Entry> entries;
    Check(a, mods, bad, entries);
    if (mods.empty()) return nullptr;
    auto over = std::make_shared<kernel::FileOverlay>();
    over->size = (a.size + kSector - 1) / kSector * kSector;
    for (auto& [key, e] : entries) {
        struct Part { const Splice* s; const Mod* m; };
        std::vector<Part> parts;
        for (auto& m : mods)
            for (const Change& c : m->changes)
                if (c.key == key)
                    for (const Splice& s : c.splices) parts.push_back({&s, m.get()});
        if (parts.empty()) continue;
        std::stable_sort(parts.begin(), parts.end(), [](const Part& x, const Part& y) {
            return x.s->from != y.s->from ? x.s->from < y.s->from : x.s->to < y.s->to;
        });
        auto start = [&, &e = e](uint32_t i) { return i < e.starts.size() ? size_t(e.starts[i]) : e.data.size(); };
        Bytes out;
        size_t p = 0;
        for (const Part& part : parts) {
            const size_t to = start(part.s->from);
            out.insert(out.end(), e.data.begin() + ptrdiff_t(p), e.data.begin() + ptrdiff_t(to));
            for (uint32_t b : part.s->blobs) out.insert(out.end(), part.m->blobs[b].begin(), part.m->blobs[b].end());
            p = start(part.s->to);
        }
        out.insert(out.end(), e.data.begin() + ptrdiff_t(p), e.data.end());
        if (over->size > 0xF0000000u) break;
        Bytes place;
        Put32(place, uint32_t(over->size));
        over->pieces[a.at.at(key).second] = std::move(place);
        Bytes packed = Packed(out);
        const size_t n = packed.size();
        LOGR("mods: entry %08X rebuilt, %zu to %zu bytes, %zu packed", key, e.data.size(), out.size(), n);
        over->pieces[over->size] = std::move(packed);
        over->size += n;
    }
    // the game reads an entry ahead in whole blocks and waits for ever for one that the end of the file cuts short
    over->size += kReadAhead;
    return over;
}

// ---- scripts

// The data of a script's record: the size of its variables, the size of its code, the code (instructions of a value, a
// 16-bit number, a byte and the kind), the size of its texts, the texts.
enum : uint8_t { kCall = 0x1b, kProcedure = 0x1c, kProcedureEnd = 0x1d, kCodeEnd = 0x1f };  // kinds
struct Code { const uint8_t* at; uint32_t size; const uint8_t* text; uint32_t texts; };
bool ReadCode(const uint8_t* record, Code& c) {  // a whole record, with its header
    const uint32_t size = U32(record);
    record += 12;
    if (size < 12) return false;
    c = {record + 8, U32(record + 4), nullptr, 0};
    if (!c.size || c.size % 8 || c.size > size - 8 || c.at[c.size - 1] != kCodeEnd) return false;
    if (size - 8 - c.size >= 4) {
        c.text = c.at + c.size + 4;
        c.texts = std::min(U32(c.at + c.size), size - 12 - c.size);
    }
    return true;
}
uint32_t Number(const uint8_t* instruction) { uint16_t n; std::memcpy(&n, instruction + 4, 2); return n; }

// The running mods' scripts and the procedures they call, and those call. The game's scripts are built into the program
// with theirs, so it never loads a procedure's code; each is in one script of the archive, often in another entry.
std::map<uint32_t, Script> Scripts(std::string path, List mods) {
    const auto began = std::chrono::steady_clock::now();
    std::map<uint32_t, Script> out;
    struct Body { Bytes code, text; };
    using Bodies = std::unordered_map<uint32_t, Body>;
    Bodies bodies;
    auto search = [](Bodies& into, const uint8_t* record) {
        Code c;
        if (!ReadCode(record, c)) return;
        for (uint32_t i = 0; i < c.size; i += 8) {
            if (c.at[i + 7] != kProcedure) continue;
            uint32_t e = i;
            while (e < c.size && c.at[e + 7] != kProcedureEnd) e += 8;
            if (e >= c.size) return;
            Body b{{c.at + i, c.at + e + 8}, c.text ? Bytes(c.text, c.text + c.texts) : Bytes{}};
            into.try_emplace(Number(c.at + i), std::move(b));
            i = e;
        }
    };
    for (auto& m : mods)
        for (const Bytes& b : m->blobs) {
            Code c;
            if (!ReadCode(b.data(), c)) continue;
            out[U32(&b[8])].code.assign(c.at, c.at + c.size);
            search(bodies, b.data());  // a mod's version of a procedure comes before the archive's
        }
    auto complete = [&](Script& s) {
        std::vector<uint32_t> want;
        auto calls = [&](const Bytes& code) {
            for (size_t i = 0; i < code.size(); i += 8)
                if (code[i + 7] == kCall && std::find(want.begin(), want.end(), Number(&code[i])) == want.end()) want.push_back(Number(&code[i]));
        };
        s.procs.clear(); s.texts.clear(); s.procedures.clear(); s.missing = 0;
        calls(s.code);
        for (size_t i = 0; i < want.size(); i++) {
            auto b = bodies.find(want[i]);
            if (b == bodies.end()) { s.missing = want[i]; return false; }
            s.procedures.push_back({want[i], uint32_t(s.procs.size()), uint32_t(b->second.code.size()), uint32_t(s.texts.size()), uint32_t(b->second.text.size())});
            s.procs.insert(s.procs.end(), b->second.code.begin(), b->second.code.end());
            s.texts.insert(s.texts.end(), b->second.text.begin(), b->second.text.end());
            calls(b->second.code);
        }
        return true;
    };
    auto all = [&] {
        bool done = true;
        for (auto& [key, s] : out) done = complete(s) && done;
        return done;
    };
    if (!all()) {
        const Archive a(path);
        std::vector<uint32_t> keys;
        for (auto& [key, at] : a.at) keys.push_back(key);
        std::atomic<size_t> next{0};
        std::atomic<bool> done{false};
        std::mutex lock;
        auto work = [&] {
            Bytes e;
            while (!done) {
                const size_t i = next++;
                if (i >= keys.size()) return;
                if (!a.Entry(keys[i], e)) continue;
                Bodies found;
                for (size_t p = 0; p + 12 <= e.size() && U32(&e[p + 4]) == kMagic && U32(&e[p]) <= e.size() - p - 12; p += 12 + size_t(U32(&e[p])))
                    search(found, &e[p]);
                if (found.empty()) continue;
                std::lock_guard<std::mutex> l(lock);
                bodies.merge(found);  // each number is one procedure throughout the archive
                if (!done && all()) done = true;
            }
        };
        std::vector<std::thread> more(std::clamp(std::thread::hardware_concurrency() / 2, 1u, 6u) - 1);
        for (auto& t : more) t = std::thread(work);
        work();
        for (auto& t : more) t.join();
    }
    if (!out.empty())
        LOGR("mods: %zu script%s made ready in %d ms", out.size(), out.size() == 1 ? "" : "s",
             int(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count()));
    return out;
}

// ---- the folder and the list

struct Known { fs::file_time_type time; uint64_t size; std::shared_ptr<const Mod> mod; };
std::mutex g_lock;
std::map<fs::path, Known> g_known;
List g_list;                      // this game's, by name
uint32_t g_others = 0;
std::chrono::steady_clock::time_point g_looked;
List g_wanted;                    // chosen as the game started
bool g_built = false;
std::shared_ptr<const kernel::FileOverlay> g_over;
std::vector<std::string> g_running;
std::shared_future<std::map<uint32_t, Script>> g_scripts;  // the running mods' scripts by key
std::atomic<bool> g_ready{false};                          // g_scripts is there
std::string g_path;               // the archive, as the game opened it
Problems g_problems;              // of the chosen ones, from the last check
std::string g_checked;            // what that check was of

std::vector<std::string> Chosen() {
    std::vector<std::string> out;
    for (size_t s = 0; s <= g_enabled.size();) {
        const size_t e = std::min(g_enabled.find('|', s), g_enabled.size());
        if (e > s) out.push_back(g_enabled.substr(s, e - s));
        s = e + 1;
    }
    return out;
}
bool Has(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); }

std::vector<fs::path> Folders() {
    std::vector<fs::path> f;
    if (!app::Args().data.empty()) f.push_back(app::Args().data / "mods");
    f.push_back(app::ExeDir() / "mods");
    return f;
}

void Look() {  // g_lock held
    g_looked = std::chrono::steady_clock::now();
    g_list.clear();
    g_others = 0;
    std::vector<std::string> seen;
    for (const fs::path& folder : Folders()) {
        std::error_code ec;
        for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
            std::string ext = Utf8(it->path().extension());
            for (char& c : ext) c = char(std::tolower(uint8_t(c)));
            std::error_code e2, e3;
            const auto time = it->last_write_time(e2);
            const uint64_t size = it->file_size(e3);
            const std::string name = Utf8(it->path().filename());
            if (ext != ".jtmod" || e2 || e3 || Has(seen, name) || name.find('|') != std::string::npos) continue;
            seen.push_back(name);
            Known& k = g_known[it->path()];
            if (!k.mod || k.time != time || k.size != size) {
                k = {time, size, Load(it->path())};
                LOGR("mods: %s: \"%s\" %s by %s, for %s%s%s", name.c_str(), k.mod->name.c_str(), k.mod->version.c_str(),
                     k.mod->author.c_str(), k.mod->game.empty() ? "?" : k.mod->game.c_str(), k.mod->problem.empty() ? "" : ": ", k.mod->problem.c_str());
            }
            if (!k.mod->game.empty() && k.mod->game != kGame) g_others++;
            else g_list.push_back(k.mod);
        }
    }
    std::stable_sort(g_list.begin(), g_list.end(), [](auto& a, auto& b) { return a->name < b->name; });
}

List ChosenMods() {  // g_lock held
    const std::vector<std::string> want = Chosen();
    List out;
    for (auto& m : g_list)
        if (m->problem.empty() && Has(want, m->file)) out.push_back(m);
    return out;
}

// the chosen mods tried against the game's archive away from the game's threads: the menu says what is wrong with one
// before the next start
void Recheck() {  // g_lock held
    static bool busy = false;
    std::string now = g_enabled;
    for (auto& m : g_list) now += "\n" + m->file + std::to_string(reinterpret_cast<uintptr_t>(m.get()));
    if (busy || g_path.empty() || now == g_checked) return;
    g_checked = now;
    List mods = ChosenMods();
    if (mods.empty()) { g_problems.clear(); return; }
    busy = true;
    std::thread([mods = std::move(mods), path = g_path]() mutable {
        Problems bad;
        const Archive a(path);
        std::map<uint32_t, Entry> entries;
        Check(a, mods, bad, entries);
        std::lock_guard<std::mutex> l(g_lock);
        g_problems = std::move(bad);
        busy = false;
    }).detach();
}

std::shared_ptr<const kernel::FileOverlay> Overlay(const std::string& name) {
    static constexpr char kArchive[] = "prince.bf";
    constexpr size_t n = sizeof kArchive - 1;
    if (name.size() < n || name.compare(name.size() - n, n, kArchive) || (name.size() > n && name[name.size() - n - 1] != '\\')) return nullptr;
    std::lock_guard<std::mutex> l(g_lock);
    g_path = name;
    if (!g_built) {
        g_built = true;
        if (g_wanted.empty()) return nullptr;
        const auto t = std::chrono::steady_clock::now();
        Problems bad;
        g_over = Build(name, g_wanted, bad);
        for (auto& m : g_wanted) {
            auto b = bad.find(m->file);
            if (b == bad.end()) g_running.push_back(m->file);
            LOGR("mods: \"%s\" %s%s", m->name.c_str(), b == bad.end() ? "is on" : "left out: ", b == bad.end() ? "" : b->second.c_str());
        }
        List on;
        for (auto& m : g_wanted)
            if (g_over && Has(g_running, m->file)) on.push_back(m);
        if (!on.empty()) {
            g_scripts = std::async(std::launch::async, Scripts, name, std::move(on)).share();
            g_ready.store(true, std::memory_order_release);
        }
        LOGR("mods: ready in %d ms", int(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t).count()));
    }
    return g_over;
}
}  // namespace

void Init() {
    std::lock_guard<std::mutex> l(g_lock);
    Look();
    g_wanted = ChosenMods();
    kernel::SetFileOverlay(Overlay);
}

const Script* ScriptOf(uint32_t key) {
    if (!g_ready.load(std::memory_order_acquire)) return nullptr;
    static const std::map<uint32_t, Script>& all = g_scripts.get();
    auto s = all.find(key);
    return s == all.end() ? nullptr : &s->second;
}

std::vector<app::ModRow> Rows() {
    std::lock_guard<std::mutex> l(g_lock);
    if (std::chrono::steady_clock::now() - g_looked > std::chrono::seconds(2)) Look();  // files put in the folder show up
    Recheck();
    const std::vector<std::string> on = Chosen();
    std::vector<app::ModRow> out;
    for (auto& m : g_list) {
        app::ModRow r{m->file, m->name, m->author, m->version, m->about, m->problem};
        r.on = Has(on, m->file);
        r.running = Has(g_running, m->file);
        r.usable = m->problem.empty();
        if (r.on)
            if (auto p = g_problems.find(m->file); r.problem.empty() && p != g_problems.end()) r.problem = p->second;
        out.push_back(std::move(r));
    }
    return out;
}

void Set(const std::string& file, bool on) {
    std::lock_guard<std::mutex> l(g_lock);
    std::vector<std::string> v = Chosen();
    std::erase(v, file);
    if (on) v.push_back(file);
    g_enabled.clear();
    for (auto& s : v) g_enabled += (g_enabled.empty() ? "" : "|") + s;
    LOGR("mods: %s turned %s (at the next start)", file.c_str(), on ? "on" : "off");
}

fs::path Folder() {
    const fs::path f = Folders().front();
    std::error_code ec;
    fs::create_directories(f, ec);
    return f;
}
}  // namespace mods
