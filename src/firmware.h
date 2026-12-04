// Bytes for the hex view: a binary file, read a part at a time, or the segments of a
// firmware image read from S-record or Intel HEX files. Also searching in them.
#pragma once
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace firmware {

struct Segment {
    uint64_t address = 0;
    std::string data;
};

struct Image {
    std::vector<Segment> segments;  // sorted by address, not touching each other
    std::string header;             // the text of an S0 record
    std::string start;              // the start address, as text, if the file gives one
    std::string problem;            // the first problem found, if any
    size_t problemLine = 0;
};

enum class Format { SRecord, IntelHex };

inline int HexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

// Decodes the hex digits of a record. Returns false if they are not pairs of hex digits.
inline bool Bytes(const char* s, size_t n, std::string& out) {
    if (n % 2) return false;
    out.resize(n / 2);
    for (size_t i = 0; i < n; i += 2) {
        const int a = HexDigit(s[i]), b = HexDigit(s[i + 1]);
        if (a < 0 || b < 0) return false;
        out[i / 2] = (char)(a << 4 | b);
    }
    return true;
}

inline std::string Hex(uint64_t v, int digits = 8) {
    char s[32];
    snprintf(s, sizeof s, "0x%0*llX", digits, (unsigned long long)v);
    return s;
}

// Reads the records of a file. Returns false if the file does not look like that format.
// Bad records are skipped, and the first problem is noted.
inline bool Parse(const std::string& text, Format format, Image& img) {
    img = {};
    std::vector<Segment> pieces;
    auto problem = [&](size_t line, const char* what) {
        if (img.problem.empty()) {
            img.problem = what;
            img.problemLine = line;
        }
    };
    auto add = [&](uint64_t address, const char* p, size_t n) {
        if (!n) return;
        if (!pieces.empty() && pieces.back().address + pieces.back().data.size() == address) pieces.back().data.append(p, n);
        else pieces.push_back({address, std::string(p, n)});
    };
    const char lead = format == Format::SRecord ? 'S' : ':';
    size_t pos = 0, lineNo = 0, records = 0, dataRecords = 0;
    bool done = false;  // after the end record of an Intel HEX file
    uint64_t base = 0;  // from Intel HEX extended address records
    std::string b;
    while (pos < text.size() && !done) {
        size_t end = text.find('\n', pos);
        if (end == std::string::npos) end = text.size();
        size_t a = pos, z = end;
        pos = end + 1;
        lineNo++;
        while (a < z && (unsigned char)text[a] <= ' ') a++;
        while (z > a && (unsigned char)text[z - 1] <= ' ') z--;
        if (a == z) continue;
        if (text[a] != lead) {
            if (!records) return false;  // not this format at all
            problem(lineNo, "A line that is not a record");
            continue;
        }
        records++;
        if (format == Format::SRecord) {
            if (z - a < 4 || text[a + 1] < '0' || text[a + 1] > '9' || !Bytes(text.data() + a + 2, z - a - 2, b)) {
                if (records == 1) return false;
                problem(lineNo, "A record that is not valid hex");
                continue;
            }
            const int type = text[a + 1] - '0';
            if (b.size() < 2 || (unsigned char)b[0] != b.size() - 1) { problem(lineNo, "A record with the wrong length"); continue; }
            unsigned sum = 0;
            for (char c : b) sum += (unsigned char)c;
            if ((sum & 0xFF) != 0xFF) { problem(lineNo, "A record with a wrong checksum"); continue; }
            static const int addressBytes[10] = {2, 2, 3, 4, 0, 2, 3, 4, 3, 2};
            const size_t ab = addressBytes[type];
            if (!ab || b.size() < 2 + ab) { problem(lineNo, "A record of a type that is not known"); continue; }
            uint64_t address = 0;
            for (size_t i = 0; i < ab; i++) address = address << 8 | (unsigned char)b[1 + i];
            const char* data = b.data() + 1 + ab;
            const size_t n = b.size() - 2 - ab;
            if (type >= 1 && type <= 3) {
                add(address, data, n);
                dataRecords++;
            } else if (type == 0) {
                img.header.assign(data, n);
            } else if (type == 5 || type == 6) {
                if (address != (dataRecords & (type == 5 ? 0xFFFF : 0xFFFFFF))) problem(lineNo, "The record count does not match");
            } else if (type >= 7) {
                img.start = Hex(address, (int)ab * 2);
                dataRecords = 0;  // files that are several files put together count again
            }
        } else {
            if (!Bytes(text.data() + a + 1, z - a - 1, b) || b.size() < 5) {
                if (records == 1) return false;
                problem(lineNo, "A record that is not valid hex");
                continue;
            }
            const size_t n = (unsigned char)b[0];
            if (b.size() != n + 5) { problem(lineNo, "A record with the wrong length"); continue; }
            unsigned sum = 0;
            for (char c : b) sum += (unsigned char)c;
            if (sum & 0xFF) { problem(lineNo, "A record with a wrong checksum"); continue; }
            const uint64_t address = (unsigned char)b[1] << 8 | (unsigned char)b[2];
            const unsigned char* d = (const unsigned char*)b.data() + 4;
            switch (b[3]) {
            case 0: add(base + address, b.data() + 4, n); break;
            case 1: done = true; break;
            case 2: if (n == 2) base = (uint64_t)(d[0] << 8 | d[1]) << 4; break;
            case 4: if (n == 2) base = (uint64_t)(d[0] << 8 | d[1]) << 16; break;
            case 3:
                if (n == 4) {
                    char s[32];
                    snprintf(s, sizeof s, "%02X%02X:%02X%02X (CS:IP)", d[0], d[1], d[2], d[3]);
                    img.start = s;
                }
                break;
            case 5: if (n == 4) img.start = Hex((uint64_t)d[0] << 24 | d[1] << 16 | d[2] << 8 | d[3]); break;
            default: problem(lineNo, "A record of a type that is not known");
            }
        }
    }
    if (!records) return false;
    // Records may come in any order: sort them, and join those that touch
    std::stable_sort(pieces.begin(), pieces.end(), [](const Segment& x, const Segment& y) { return x.address < y.address; });
    uint64_t overlap = 0;
    for (auto& p : pieces) {
        if (!img.segments.empty()) {
            Segment& last = img.segments.back();
            const uint64_t end = last.address + last.data.size();
            if (p.address <= end) {
                const uint64_t skip = std::min<uint64_t>(end - p.address, p.data.size());
                overlap += skip;
                const uint64_t at = p.address - last.address;
                last.data.replace((size_t)at, (size_t)skip, p.data, 0, (size_t)skip);  // the later record wins
                last.data.append(p.data, (size_t)skip);
                continue;
            }
        }
        img.segments.push_back(std::move(p));
    }
    if (overlap && img.problem.empty()) img.problem = "Some addresses are given more than once (" + std::to_string(overlap) + " bytes)";
    return true;
}

// What a hex view shows.
struct Data {
    std::filesystem::path file;          // a binary file, read when needed
    uint64_t fileSize = 0;
    std::shared_ptr<const Image> image;  // or the segments of a firmware image

    size_t Count() const { return image ? image->segments.size() : 1; }
    uint64_t Address(size_t i) const { return image ? image->segments[i].address : 0; }
    uint64_t Size(size_t i) const { return image ? image->segments[i].data.size() : fileSize; }

    bool Read(size_t i, uint64_t offset, uint64_t length, std::string& out) const {
        out.clear();
        if (i >= Count() || offset > Size(i)) return false;
        length = std::min(length, Size(i) - offset);
        if (image) {
            out.assign(image->segments[i].data, (size_t)offset, (size_t)length);
            return true;
        }
        std::ifstream in(file, std::ios::binary);
        if (!in) return false;
        in.seekg((std::streamoff)offset);
        out.resize((size_t)length);
        in.read(out.data(), (std::streamsize)length);
        out.resize((size_t)in.gcount());
        return true;
    }
};

inline void LowerAscii(std::string& s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c += 32;
}

// Finds bytes, a few MB at a time. Forward: the first match at or after (segment, offset), going on
// from the start when the end is reached; backward: the last match before it. Text ignores case.
inline bool Find(const Data& d, bool forward, size_t segment, uint64_t offset, std::string needle, bool ignoreCase,
                 const std::atomic<bool>& stop, const std::function<void(double)>& progress,
                 size_t& foundSegment, uint64_t& foundOffset, bool& wrapped) {
    wrapped = false;
    if (needle.empty() || !d.Count()) return false;
    if (ignoreCase) LowerAscii(needle);
    const uint64_t kPart = 4 << 20, n = needle.size();
    uint64_t total = 0, done = 0;
    for (size_t i = 0; i < d.Count(); i++) total += d.Size(i);
    total = std::max<uint64_t>(total, 1);
    std::string buf;
    // Looks for a match that starts in [a, b) of segment i.
    auto scan = [&](size_t i, uint64_t a, uint64_t b) -> bool {
        if (forward) {
            for (uint64_t at = a; at < b; at += kPart) {
                if (stop) return false;
                const uint64_t len = std::min(kPart, b - at);
                if (!d.Read(i, at, len + n - 1, buf)) return false;
                if (ignoreCase) LowerAscii(buf);
                const size_t k = buf.find(needle);
                if (k != std::string::npos && k < len) {
                    foundSegment = i;
                    foundOffset = at + k;
                    return true;
                }
                done += len;
                progress(std::min(1.0, (double)done / total));
            }
        } else {
            for (uint64_t at = b; at > a;) {
                if (stop) return false;
                const uint64_t from = at - a > kPart ? at - kPart : a;
                if (!d.Read(i, from, at - from + n - 1, buf)) return false;
                if (ignoreCase) LowerAscii(buf);
                size_t k = buf.rfind(needle);
                while (k != std::string::npos && k >= at - from) k = k ? buf.rfind(needle, k - 1) : std::string::npos;
                if (k != std::string::npos) {
                    foundSegment = i;
                    foundOffset = from + k;
                    return true;
                }
                done += at - from;
                progress(std::min(1.0, (double)done / total));
                at = from;
            }
        }
        return false;
    };
    const size_t count = d.Count();
    segment = std::min(segment, count - 1);
    offset = std::min(offset, d.Size(segment));
    if (forward) {
        if (scan(segment, offset, d.Size(segment))) return true;
        for (size_t i = segment + 1; i < count; i++)
            if (scan(i, 0, d.Size(i))) return true;
        wrapped = true;
        for (size_t i = 0; i < segment; i++)
            if (scan(i, 0, d.Size(i))) return true;
        return scan(segment, 0, offset);
    }
    if (scan(segment, 0, offset)) return true;
    for (size_t i = segment; i-- > 0;)
        if (scan(i, 0, d.Size(i))) return true;
    wrapped = true;
    for (size_t i = count - 1; i > segment; i--)
        if (scan(i, 0, d.Size(i))) return true;
    return scan(segment, offset, d.Size(segment));
}

}  // namespace firmware
