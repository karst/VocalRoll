// Reads ZIP files: Vocaloid 5/6 songs, and voicebanks as they are handed out.
#pragma once
#include "Text.hpp"
#include <cstdint>
#include <cstdlib>
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#include "dgl/src/nanovg/stb_image.h" // only for unpacking
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace vr {

class Zip {
public:
    struct Entry { std::string name; unsigned method, packed, size; size_t head; };
    std::vector<Entry> entries;

    explicit Zip(const Bytes& data) : z(data) {
        if (z.size() < 22) return;
        size_t e = z.size() - 22;
        while (e && u32(e) != 0x06054b50) --e;
        if (u32(e) != 0x06054b50) return;
        size_t p = u32(e + 16);
        for (unsigned i = 0, n = u16(e + 10); i < n && u32(p) == 0x02014b50; ++i) {
            const unsigned flags = u16(p + 8), nameLen = u16(p + 28), extraLen = u16(p + 30);
            if (p + 46 + nameLen + extraLen > z.size()) return;
            std::string name(z.begin() + p + 46, z.begin() + p + 46 + nameLen);
            std::string unicode; // some programs add the real name separately
            for (size_t x = p + 46 + nameLen, end = x + extraLen; x + 4 <= end; x += 4 + u16(x + 2))
                if (u16(x) == 0x7075 && u16(x + 2) > 5 && x + 4 + u16(x + 2) <= end) unicode.assign(z.begin() + x + 9, z.begin() + x + 4 + u16(x + 2));
            // Shift-JIS may have a backslash as half of a character, so decode before looking for folders.
            name = !unicode.empty() && isUtf8(unicode) ? unicode : (flags & 0x800) || isUtf8(name) ? name : fromSjis(name);
            std::replace(name.begin(), name.end(), '\\', '/');
            const Entry entry = {name, u16(p + 10), u32(p + 20), u32(p + 24), u32(p + 42)};
            entries.push_back(entry);
            p += 46 + nameLen + extraLen + u16(p + 32);
        }
    }
    bool read(const Entry& e, std::string& out) const {
        const size_t data = e.head + 30 + u16(e.head + 26) + u16(e.head + 28);
        if (data > z.size() || e.packed > z.size() - data) return false;
        const char* const src = reinterpret_cast<const char*>(z.data() + data);
        if (e.method == 0) { out.assign(src, e.packed); return true; }
        if (e.method != 8) return false;
        int size = 0;
        char* const r = stbi_zlib_decode_malloc_guesssize_headerflag(src, int(e.packed), int(std::max(1024u, std::min(e.size + 16, 1u << 28))), &size, 0);
        if (!r) return false;
        out.assign(r, size);
        std::free(r);
        return true;
    }
    bool read(const std::string& name, std::string& out) const {
        for (const Entry& e : entries) if (e.name == name) return read(e, out);
        return false;
    }

private:
    const Bytes& z;
    unsigned u16(size_t i) const { return i + 2 <= z.size() ? unsigned(z[i] | z[i + 1] << 8) : 0u; }
    unsigned u32(size_t i) const { return u16(i) | u16(i + 2) << 16; }
};

} // namespace vr
