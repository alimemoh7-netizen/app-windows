// جزء من مفسر Pristern، يُضمّن من pristern.cpp
// ---------- ملفات ونظام: أساس مكتبات sys و shutil و zipfile ----------
vector<string> programArgs = {""};           // sys.argv: اسم البرنامج ثم ما بعده

unsigned crc32of(const string& s) {
    static unsigned table[256];
    if (!table[1])
        for (unsigned n = 0; n < 256; n++) {
            unsigned c = n;
            for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
            table[n] = c;
        }
    unsigned crc = 0xFFFFFFFFu;
    for (unsigned char c : s) crc = table[(crc ^ c) & 255] ^ (crc >> 8);
    return ~crc;
}

const size_t maxZip = 200000000;             // حد حجم ملف zip والمحتوى

string readBytes(const filesystem::path& p) {
    ifstream file(p, ios::binary);
    if (!file) throw runtime_error("cannot open file " + p.u8string());
    file.seekg(0, ios::end);
    auto size = file.tellg();
    if (size < 0 || (size_t)size > maxZip) throw runtime_error("file too large");
    file.seekg(0);
    string s((size_t)size, '\0');
    file.read(&s[0], size);
    return s;
}

void writeBytes(const filesystem::path& p, const string& data) {
    ofstream file(p, ios::binary);
    file.write(data.data(), data.size());
    file.flush();
    if (!file) throw runtime_error("cannot write file " + p.u8string());
}

struct ZipEntry { string name; unsigned method, crc, csize, size, when; size_t local; string data; };

[[noreturn]] void badZip() { throw runtime_error("not a zip file or it is damaged"); }

unsigned le(const string& s, size_t at, int bytes) {
    if (at + bytes > s.size()) badZip();
    unsigned n = 0;
    for (int k = bytes - 1; k >= 0; k--) n = (n << 8) | (unsigned char)s[at + k];
    return n;
}

vector<ZipEntry> readZip(const string& s) {
    if (s.size() < 22) badZip();
    size_t end = s.size() - 22;
    while (le(s, end, 4) != 0x06054b50) {
        if (end == 0 || s.size() - end > 65557) badZip();
        end--;
    }
    unsigned count = le(s, end + 10, 2);
    size_t at = le(s, end + 16, 4);
    if (count == 0xFFFF || at == 0xFFFFFFFFu) throw runtime_error("zip64 files are not supported");
    vector<ZipEntry> all;
    for (unsigned k = 0; k < count; k++) {
        if (le(s, at, 4) != 0x02014b50) badZip();
        if (le(s, at + 8, 2) & 1) throw runtime_error("encrypted zip files are not supported");
        ZipEntry e;
        e.method = le(s, at + 10, 2); e.when = le(s, at + 12, 4); e.crc = le(s, at + 16, 4);
        e.csize = le(s, at + 20, 4); e.size = le(s, at + 24, 4);
        unsigned n = le(s, at + 28, 2), extra = le(s, at + 30, 2), comment = le(s, at + 32, 2);
        size_t header = le(s, at + 42, 4);
        if (at + 46 + n > s.size() || le(s, header, 4) != 0x04034b50) badZip();
        e.name = s.substr(at + 46, n);
        size_t start = header + 30 + le(s, header + 26, 2) + le(s, header + 28, 2);
        if (start + e.csize > s.size()) badZip();
        e.data = s.substr(start, e.csize);
        all.push_back(e);
        at += 46 + n + extra + comment;
    }
    return all;
}

string unzip(const ZipEntry& e) {
    if (e.size > maxZip) throw runtime_error("file too large");
    string out;
    if (e.method == 0) out = e.data;
    else if (e.method == 8) {
        try {
            Inflater inflater{e.data, 0};
            out = inflater.run(e.size);
        } catch (const runtime_error&) { badZip(); }
    } else throw runtime_error("this zip compression is not supported");
    if (out.size() != e.size || crc32of(out) != e.crc) badZip();
    return out;
}

void writeZip(const filesystem::path& p, const vector<ZipEntry>& all) {
    string out, central;
    auto put = [](string& s, unsigned n, int bytes) { for (int k = 0; k < bytes; k++) s += (char)(n >> (8 * k)); };
    if (all.size() >= 65535) throw runtime_error("too many files for a zip file");
    for (const ZipEntry& e : all) {
        size_t header = out.size();
        put(out, 0x04034b50, 4); put(out, 20, 2); put(out, 0x800, 2); put(out, e.method, 2);
        put(out, e.when, 4); put(out, e.crc, 4); put(out, e.csize, 4); put(out, e.size, 4);
        put(out, (unsigned)e.name.size(), 2); put(out, 0, 2);
        out += e.name;
        out += e.data;
        put(central, 0x02014b50, 4); put(central, 20, 2); put(central, 20, 2); put(central, 0x800, 2);
        put(central, e.method, 2); put(central, e.when, 4); put(central, e.crc, 4);
        put(central, e.csize, 4); put(central, e.size, 4); put(central, (unsigned)e.name.size(), 2);
        put(central, 0, 2); put(central, 0, 2); put(central, 0, 2); put(central, 0, 2);
        put(central, e.name.back() == '/' ? 16 : 0, 4); put(central, (unsigned)header, 4);
        central += e.name;
        if (out.size() > maxZip) throw runtime_error("file too large");
    }
    size_t start = out.size();
    out += central;
    put(out, 0x06054b50, 4); put(out, 0, 2); put(out, 0, 2);
    put(out, (unsigned)all.size(), 2); put(out, (unsigned)all.size(), 2);
    put(out, (unsigned)central.size(), 4); put(out, (unsigned)start, 4); put(out, 0, 2);
    writeBytes(p, out);
}

unsigned dosTime() {
    time_t t = time(nullptr);
    tm* now = localtime(&t);
    unsigned day = ((now->tm_year - 80) << 9) | ((now->tm_mon + 1) << 5) | now->tm_mday;
    return (day << 16) | (now->tm_hour << 11) | (now->tm_min << 5) | (now->tm_sec / 2);
}

// اسم آمن داخل الأرشيف: بلا .. ولا مسار مطلق ولا حرف قرص
string safeName(const string& name) {
    string out, part;
    for (size_t k = 0; k <= name.size(); k++) {
        char c = k < name.size() ? name[k] : '/';
        if (c != '/' && c != '\\') { part += c; continue; }
        if (part.size() >= 2 && part[1] == ':') part = part.substr(2);
        if (!part.empty() && part != "." && part != "..") out += (out.empty() ? "" : "/") + part;
        part.clear();
    }
    return out;
}

Value filesCall(const string& name, const vector<Value>& a) {
    namespace fs = std::filesystem;
    if (name == "_sys_argv") {
        vector<Value> out;
        for (const string& s : programArgs) out.push_back(Value(s));
        return Value::List(out);
    }
    if (name == "_sys_platform") {
#ifdef _WIN32
        return Value(string("win32"));
#elif defined(__APPLE__)
        return Value(string("darwin"));
#else
        return Value(string("linux"));
#endif
    }
    if (name == "_sys_exit") {
        cout << flush;
        exit((int)a[0].asNumber());
    }
    auto text = [&](size_t k) {
        if (a[k].type != Value::TEXT || a[k].text.empty()) throw runtime_error(name + " needs a file name");
        return fs::u8path(a[k].text);
    };
    try {
        if (name == "_fs_copy") {
            fs::path from = text(0), to = text(1);
            if (fs::exists(to) && fs::equivalent(from, to)) throw runtime_error("source and target are the same file");
            fs::copy_file(from, to, fs::copy_options::overwrite_existing);
            return Value(a[1].text);
        }
        if (name == "_fs_makedirs") { fs::create_directories(text(0)); return Value(a[0].text); }
        if (name == "_fs_inside") {             // هل a[1] داخل المجلد a[0]
            fs::path base = fs::weakly_canonical(text(0)), other = fs::weakly_canonical(text(1));
            auto b = base.begin(), o = other.begin();
            for (; b != base.end() && !b->empty(); ++b, ++o)
                if (o == other.end() || *o != *b) return Value::Bool(false);
            return Value::Bool(true);
        }
        if (name == "_fs_disk_usage") {
            fs::space_info s = fs::space(text(0));
            return Value::List({Value((long long)s.capacity), Value((long long)(s.capacity - s.free)),
                                Value((long long)s.available)});
        }
        if (name == "_zip_check") {
            try { readZip(readBytes(text(0))); } catch (const runtime_error&) { return Value::Bool(false); }
            return Value::Bool(true);
        }
        if (name == "_zip_list") {
            vector<Value> out;
            for (const ZipEntry& e : readZip(readBytes(text(0))))
                out.push_back(Value::List({Value(e.name), Value((long long)e.size), Value((long long)e.csize),
                                           Value((long long)e.method)}));
            return Value::List(out);
        }
        if (name == "_zip_read" || name == "_zip_extract") {
            for (const ZipEntry& e : readZip(readBytes(text(0)))) {
                if (e.name != a[1].show()) continue;
                if (name == "_zip_read") {
                    if (e.size > 10000000) throw runtime_error("file too large");
                    return Value(unzip(e));
                }
                string safe = safeName(e.name);
                if (safe.empty()) return Value(string());
                fs::path target = text(2) / fs::u8path(safe);
                if (e.name.back() == '/') fs::create_directories(target);
                else {
                    if (target.has_parent_path()) fs::create_directories(target.parent_path());
                    writeBytes(target, unzip(e));
                }
                return Value(target.u8string());
            }
            throw runtime_error("no file named " + a[1].show() + " in the zip file");
        }
        if (name == "_zip_write") {             // (الملف، [[الاسم، من ملف؟، المحتوى]]، الضغط، إلحاق؟)
            fs::path target = text(0);
            vector<ZipEntry> all;
            if (a[3].truth() && fs::exists(target)) all = readZip(readBytes(target));
            if (a[1].type != Value::LIST) throw runtime_error("a list of files is needed");
            size_t total = 0;
            for (const Value& item : *a[1].items) {
                const vector<Value>& v = *item.items;
                ZipEntry e;
                e.name = safeName(v[0].show());
                if (e.name.empty()) throw runtime_error("a file in a zip needs a name");
                string content;
                if (v[1].truth()) {
                    fs::path source = fs::u8path(v[2].show());
                    if (fs::is_directory(source)) e.name += "/";
                    else content = readBytes(source);
                } else {
                    content = v[2].show();
                    if (v[0].show().back() == '/') e.name += "/";
                }
                total += content.size();
                if (total > maxZip) throw runtime_error("file too large");
                e.size = (unsigned)content.size(); e.crc = crc32of(content); e.when = dosTime();
                e.method = 0; e.local = 0;
                if (a[2].asNumber() == 8 && !content.empty()) {
                    string packed = deflateRaw(content);
                    e.method = 8;
                    e.data = packed;
                } else e.data = content;
                e.csize = (unsigned)e.data.size();
                all.push_back(e);
            }
            writeZip(target, all);
            return Value();
        }
    } catch (const fs::filesystem_error& e) {
        throw runtime_error("file operation failed: " + e.code().message());
    }
    throw runtime_error("unknown function " + name);
}
