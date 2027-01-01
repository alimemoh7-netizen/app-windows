// جزء من مفسر Pristern، يُضمّن من pristern.cpp
// ---------- ضغط zlib و gzip وأرشيف tar ----------
namespace compress {
using formats::byteList;

const size_t dataLimit = 20000000;

// البيانات نص (UTF-8) أو قائمة بايتات
string input(const Value& v) {
    if (v.type == Value::TEXT) return v.text;
    return formats::bytesOf(v);
}

unsigned adler(const string& s) {
    unsigned a = 1, b = 0;
    for (unsigned char c : s) { a = (a + c) % 65521; b = (b + a) % 65521; }
    return b * 65536 + a;
}

string little(unsigned n) { string r; for (int k = 0; k < 4; k++) r += (char)(n >> (8 * k)); return r; }
string big(unsigned n) { string r; for (int k = 3; k >= 0; k--) r += (char)(n >> (8 * k)); return r; }

string inflate(const string& data, size_t& at) {
    Inflater inflater{data, at};
    try {
        string out = inflater.run(dataLimit);
        at = inflater.at;
        return out;
    } catch (const runtime_error&) {
        throw runtime_error("the compressed data is damaged or larger than 20 MB");
    }
}

string zlibPack(const string& raw) { return "\x78\x9c" + deflateRaw(raw) + big(adler(raw)); }
string gzipPack(const string& raw, unsigned when) {
    return string("\x1f\x8b\x08\x00", 4) + little(when) + string("\x00\xff", 2) + deflateRaw(raw) + little(crc32of(raw)) + little((unsigned)raw.size());
}

string zlibUnpack(const string& z) {
    if (z.size() < 6 || (z[0] & 15) != 8 || (((unsigned char)z[0] << 8 | (unsigned char)z[1]) % 31) || (z[1] & 32))
        throw runtime_error("this is not zlib data");
    size_t at = 2;
    string out = inflate(z, at);
    if (at + 4 > z.size() || z.compare(at, 4, big(adler(out))) != 0) throw runtime_error("the zlib data is damaged");
    return out;
}

string gzipUnpack(const string& z) {
    string all;
    size_t start = 0;
    do {                                                  // قد يكون الملف عدة أجزاء متتالية
        if (z.size() - start < 18 || (unsigned char)z[start] != 0x1f || (unsigned char)z[start + 1] != 0x8b || z[start + 2] != 8)
            throw runtime_error("this is not gzip data");
        int flags = (unsigned char)z[start + 3];
        size_t at = start + 10;
        if (flags & 4) at += 2 + ((unsigned char)z[at] | (unsigned char)z[at + 1] << 8);
        for (int f : {8, 16})
            if (flags & f) { while (at < z.size() && z[at]) at++; at++; }
        if (flags & 2) at += 2;
        if (at >= z.size()) throw runtime_error("the gzip data is damaged");
        string out = inflate(z, at);
        if (at + 8 > z.size() || z.compare(at, 4, little(crc32of(out))) != 0 || z.compare(at + 4, 4, little((unsigned)out.size())) != 0)
            throw runtime_error("the gzip data is damaged");
        all += out;
        if (all.size() > dataLimit) throw runtime_error("the data is larger than 20 MB");
        start = at + 8;
        while (start < z.size() && !z[start]) start++;
    } while (start < z.size());
    return all;
}

// ----- tar -----
struct Entry { string name; size_t size = 0, at = 0; char type = '0'; };

string archiveBytes(const filesystem::path& p) {
    string s = readBytes(p);
    if (s.size() > 2 && (unsigned char)s[0] == 0x1f && (unsigned char)s[1] == 0x8b) return gzipUnpack(s);
    return s;
}

size_t octal(const char* p, int n) {
    if ((unsigned char)p[0] & 0x80) {                    // الصيغة الثنائية للأحجام الكبيرة
        size_t v = 0;
        for (int k = 1; k < n; k++) v = (v << 8) | (unsigned char)p[k];
        return v;
    }
    size_t v = 0;
    for (int k = 0; k < n; k++)
        if (p[k] >= '0' && p[k] <= '7') v = v * 8 + (p[k] - '0');
        else if (p[k] != ' ' || v) break;
    return v;
}

vector<Entry> readTar(const string& s) {
    vector<Entry> all;
    string longName, paxPath;
    auto bad = []() { return runtime_error("not a tar file or it is damaged"); };
    if (s.size() < 512) throw bad();
    for (size_t at = 0; at + 512 <= s.size();) {
        const char* h = s.data() + at;
        if (!h[0]) break;
        unsigned sum = 0;
        for (int k = 0; k < 512; k++) sum += k >= 148 && k < 156 ? 32 : (unsigned char)h[k];
        if (sum != octal(h + 148, 8)) throw bad();
        Entry e;
        e.size = octal(h + 124, 12);
        e.type = h[156] ? h[156] : '0';
        e.at = at + 512;
        if (e.size > s.size() - e.at) throw bad();
        at = e.at + (e.size + 511) / 512 * 512;
        if (e.type == 'L') { longName = s.substr(e.at, e.size).c_str(); continue; }
        if (e.type == 'x') {                             // سجلات pax: "الطول مفتاح=قيمة\n"
            string records = s.substr(e.at, e.size);
            for (size_t k = 0; k < records.size();) {
                size_t n = strtoul(records.c_str() + k, nullptr, 10), space = records.find(' ', k);
                if (!n || space == string::npos || n > records.size() - k || space + 1 >= k + n) break;
                string record = records.substr(space + 1, k + n - space - 2);
                if (record.compare(0, 5, "path=") == 0) paxPath = record.substr(5);
                k += n;
            }
            continue;
        }
        if (e.type == 'g' || e.type == 'K') continue;
        e.name = string(h, strnlen(h, 100));
        if (memcmp(h + 257, "ustar", 5) == 0 && h[345]) e.name = string(h + 345, strnlen(h + 345, 155)) + "/" + e.name;
        if (!longName.empty()) e.name = longName;
        if (!paxPath.empty()) e.name = paxPath;
        longName.clear();
        paxPath.clear();
        while (e.name.size() > 1 && e.name.back() == '/') e.name.pop_back();
        all.push_back(e);
        if (all.size() > 20000) throw runtime_error("too many files in the archive");
    }
    return all;
}

void tarHeader(string& out, const string& name, size_t size, char type, unsigned long long when) {
    auto one = [&](const string& shortName, size_t n, char kind) {
        char h[512] = {0};
        memcpy(h, shortName.data(), min<size_t>(shortName.size(), 100));
        snprintf(h + 100, 8, "%07o", kind == '5' ? 0755 : 0644);
        snprintf(h + 108, 8, "%07o", 0);
        snprintf(h + 116, 8, "%07o", 0);
        snprintf(h + 124, 12, "%011llo", (unsigned long long)n);
        snprintf(h + 136, 12, "%011llo", when);
        h[156] = kind;
        memcpy(h + 257, "ustar", 5);
        memcpy(h + 263, "00", 2);
        unsigned sum = 0;
        memset(h + 148, ' ', 8);
        for (int k = 0; k < 512; k++) sum += (unsigned char)h[k];
        snprintf(h + 148, 7, "%06o", sum);
        h[155] = ' ';
        out.append(h, 512);
    };
    bool ascii = all_of(name.begin(), name.end(), [](unsigned char c) { return c < 128; });
    if (name.size() > 99 || !ascii) {                    // سجل pax مثل Python
        string body = " path=" + name + "\n";
        size_t n = body.size() + 1;
        while (to_string(n).size() + body.size() != n) n = to_string(n).size() + body.size();
        string record = to_string(n) + body;
        one("././@PaxHeader", record.size(), 'x');
        out += record;
        out.append((512 - record.size() % 512) % 512, '\0');
    }
    one(name, size, type);
}

// يمنع الخروج من مجلد الفك
bool tarSafeName(const string& name) {
    if (name.empty() || name[0] == '/' || name[0] == '\\' || name.find(':') != string::npos) return false;
    string part;
    for (char c : name + "/")
        if (c == '/' || c == '\\') { if (part == "..") return false; part.clear(); }
        else part += c;
    return true;
}
}  // namespace compress

Value compressCall(const string& name, const vector<Value>& a) {
    using namespace compress;
    namespace fs = std::filesystem;
    auto path = [&](const Value& v) { return fs::u8path(v.show()); };
    auto text = [&](const string& s, bool wanted) { return wanted ? Value(s) : byteList(s); };
    auto small = [](const string& s) {                    // القوائم محدودة الطول
        if (s.size() > 2000000) throw runtime_error("the data is too large for a list; use the file functions");
        return byteList(s);
    };
    if (name == "_z_compress") {                          // (بيانات، "zlib" أو "gzip" أو "raw")
        string raw = input(a[0]), kind = a[1].show();
        return small(kind == "gzip" ? gzipPack(raw, (unsigned)time(nullptr)) : kind == "raw" ? deflateRaw(raw) : zlibPack(raw));
    }
    if (name == "_z_decompress") {                        // (بايتات، النوع، أعد نصا)
        string z = formats::bytesOf(a[0]), kind = a[1].show(), out;
        if (kind == "gzip") out = gzipUnpack(z);
        else if (kind == "raw") { size_t at = 0; out = inflate(z, at); }
        else out = zlibUnpack(z);
        return a[2].truth() ? Value(out) : small(out);
    }
    if (name == "_z_crc32") return Value((long long)crc32of(input(a[0])));
    if (name == "_z_adler32") return Value((long long)adler(input(a[0])));
    if (name == "_gz_write") {                            // (ملف، بيانات، إلحاق)
        string packed = gzipPack(input(a[1]), (unsigned)time(nullptr));
        ofstream file(path(a[0]), ios::binary | (a[2].truth() ? ios::app : ios::trunc));
        file.write(packed.data(), packed.size());
        file.flush();
        if (!file) throw runtime_error("cannot write file " + a[0].show());
        return Value();
    }
    if (name == "_gz_read") {                             // (ملف، أعد نصا)
        string out = gzipUnpack(readBytes(path(a[0])));
        return a[1].truth() ? Value(out) : small(out);
    }
    if (name == "_tar_list") {                            // [الاسم، الحجم، النوع]
        string s = archiveBytes(path(a[0]));
        vector<Value> out;
        for (const Entry& e : readTar(s))
            out.push_back(Value::List({Value(e.name), Value((long long)e.size),
                                       Value(string(e.type == '5' ? "dir" : e.type == '0' || e.type == '7' ? "file" : "other"))}));
        return Value::List(out);
    }
    if (name == "_tar_read") {                            // (أرشيف، اسم، أعد نصا)
        string s = archiveBytes(path(a[0]));
        for (const Entry& e : readTar(s))
            if (e.name == a[1].show() && (e.type == '0' || e.type == '7'))
                return text(s.substr(e.at, e.size), a[2].truth());
        throw runtime_error("no file named " + a[1].show() + " in the archive");
    }
    if (name == "_tar_extract") {                         // (أرشيف، مجلد، الأسماء أو فارغة)
        string s = archiveBytes(path(a[0]));
        vector<Entry> all = readTar(s);
        set<string> wanted;
        if (a[2].type == Value::LIST) for (const Value& v : *a[2].items) wanted.insert(v.show());
        fs::path folder = path(a[1]);
        for (const Entry& e : all)
            if (!tarSafeName(e.name)) throw runtime_error("unsafe path in the archive: " + e.name);
        fs::create_directories(folder);
        long long done = 0;
        for (const Entry& e : all) {
            if (!wanted.empty() && !wanted.count(e.name)) continue;
            fs::path target = folder / fs::u8path(e.name);
            if (e.type == '5') fs::create_directories(target);
            else if (e.type == '0' || e.type == '7') {    // الروابط تتجاهل
                fs::create_directories(target.parent_path());
                writeBytes(target, s.substr(e.at, e.size));
            } else continue;
            done++;
        }
        return Value(done);
    }
    if (name == "_tar_write") {                           // (أرشيف، gzip، [[الاسم، المسار أو البيانات، أهو مسار]])
        string out;
        unsigned long long now = (unsigned long long)time(nullptr);
        auto add = [&](const string& inside, const string& data, char type) {
            tarHeader(out, type == '5' ? inside + "/" : inside, data.size(), type, now);
            out += data;
            out.append((512 - data.size() % 512) % 512, '\0');
            if (out.size() > maxZip) throw runtime_error("the archive is too large");
        };
        for (const Value& row : *a[2].items) {
            string inside = (*row.items)[0].show();
            for (char& c : inside) if (c == '\\') c = '/';
            while (!inside.empty() && inside[0] == '/') inside.erase(0, 1);
            if (!(*row.items)[2].truth()) { add(inside, input((*row.items)[1]), '0'); continue; }
            fs::path source = path((*row.items)[1]);
            if (fs::is_directory(source)) {
                if (!inside.empty() && inside != ".") add(inside, "", '5');
                vector<fs::path> files;
                for (auto& f : fs::recursive_directory_iterator(source)) files.push_back(f.path());
                sort(files.begin(), files.end());
                for (const fs::path& f : files) {
                    string rel = f.lexically_relative(source).generic_u8string();
                    string full = inside.empty() || inside == "." ? rel : inside + "/" + rel;
                    if (fs::is_directory(f)) add(full, "", '5');
                    else if (fs::is_regular_file(f)) add(full, readBytes(f), '0');
                }
            } else add(inside, readBytes(source), '0');
        }
        out.append(1024, '\0');
        out.append((10240 - out.size() % 10240) % 10240, '\0');
        writeBytes(path(a[0]), a[1].truth() ? gzipPack(out, (unsigned)now) : out);
        return Value((long long)a[2].items->size());
    }
    throw runtime_error("unknown function " + name);
}
