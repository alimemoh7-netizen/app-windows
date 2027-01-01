// جزء من مفسر Pristern، يُضمّن من p_exec.hpp
// ---------- استيراد ملفات C و C++ كأنها مكتبات Pristern ----------
// import name يبحث عن name.cpp أو name.c، يترجمه بمترجم g++ إلى مكتبة، ثم يولد له
// دوال وأصنافا بلغة Pristern. المكتبة المبنية (name.prm.dll) تعمل بعد ذلك بلا مترجم.
#ifdef _WIN32
extern "C" void* pristernLoadLibraryEx(const wchar_t*, void*, unsigned long) __asm__("LoadLibraryExW");
extern "C" int pristernNarrow(unsigned, unsigned long, const wchar_t*, int, char*, int, const char*, int*) __asm__("WideCharToMultiByte");
const char* cmoduleSuffix = ".prm.dll";
#else
const char* cmoduleSuffix = ".prm.so";
#endif

namespace cmod {
namespace fs = std::filesystem;

const string version = "1";                    // يتغير مع تغير صيغة الغلاف

struct Param { string type, name, fallback; bool pointer = false, writeBack = false; };
struct Func { string result, name, owner; vector<Param> params; bool constructor = false; };
struct Module { vector<Func> funcs; vector<string> classes; vector<pair<string, string>> constants; bool header = false; };

bool isWord(char c) { return isalnum((unsigned char)c) || c == '_'; }

string trim(const string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == string::npos ? "" : s.substr(a, b - a + 1);
}

vector<string> words(const string& s) {
    vector<string> out;
    for (size_t i = 0; i < s.size();) {
        if (isWord(s[i])) {
            size_t j = i;
            while (j < s.size() && isWord(s[j])) j++;
            out.push_back(s.substr(i, j - i));
            i = j;
        } else {
            if (!isspace((unsigned char)s[i])) out.push_back(string(1, s[i]));
            i++;
        }
    }
    return out;
}

bool isLiteral(const string& v) {
    if (v == "true" || v == "false") return true;
    if (v.size() >= 2 && v.front() == '"' && v.back() == '"')
        return v.find('"', 1) == v.size() - 1 && v.find('\\') == string::npos;
    size_t i = v.size() && v[0] == '-' ? 1 : 0;
    if (i >= v.size() || !isdigit((unsigned char)v[i])) return false;
    bool dot = false;
    for (; i < v.size(); i++) {
        if (v[i] == '.' && !dot) dot = true;
        else if (!isdigit((unsigned char)v[i])) return false;
    }
    return !(v.size() > 1 && v[0] == '0' && isdigit((unsigned char)v[1]));
}

string asPristern(const string& v) { return v == "true" ? "True" : v == "false" ? "False" : v; }

// يزيل التعليقات وأسطر # ، ويجمع ‎#define NAME قيمة
string clean(const string& s, Module& module) {
    string out;
    bool lineStart = true;
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (c == '/' && i + 1 < s.size() && s[i + 1] == '/') {
            while (i < s.size() && s[i] != '\n') i++;
            out += '\n'; lineStart = true;
        } else if (c == '/' && i + 1 < s.size() && s[i + 1] == '*') {
            size_t end = s.find("*/", i + 2);
            i = end == string::npos ? s.size() : end + 1;
            out += ' ';
        } else if (c == '#' && lineStart) {
            string line;
            while (i < s.size() && s[i] != '\n') {
                if (s[i] == '\\' && i + 1 < s.size() && (s[i + 1] == '\n' || s[i + 1] == '\r')) {
                    i = s.find('\n', i);
                    if (i == string::npos) { i = s.size(); break; }
                    i++; continue;
                }
                line += s[i++];
            }
            vector<string> w = words(line);
            if (w.size() > 3 && w[1] == "define") {
                size_t at = line.find(w[2], line.find("define") + 6) + w[2].size();
                string value = line.substr(at);
                size_t comment = value.find("//");
                if (comment != string::npos) value = value.substr(0, comment);
                value = trim(value);
                if (at < line.size() && line[at] != '(' && isLiteral(value)) module.constants.push_back({w[2], value});
            }
            out += '\n';
        } else if (c == '"' || c == '\'') {
            out += c;
            for (i++; i < s.size() && s[i] != c && s[i] != '\n'; i++) {
                if (s[i] == '\\' && i + 1 < s.size()) out += s[i++];
                out += s[i];
            }
            out += c; lineStart = false;
        } else {
            out += c;
            if (c == '\n') lineStart = true;
            else if (!isspace((unsigned char)c)) lineStart = false;
        }
    }
    return out;
}

// آخر موضع القوس المقابل لقوس { عند open
size_t closing(const string& s, size_t open) {
    int depth = 0;
    for (size_t i = open; i < s.size(); i++) {
        if (s[i] == '"' || s[i] == '\'') {
            char q = s[i];
            for (i++; i < s.size() && s[i] != q; i++) if (s[i] == '\\') i++;
        } else if (s[i] == '{') depth++;
        else if (s[i] == '}' && --depth == 0) return i;
    }
    return s.size();
}

// نوع مدعوم؟ يعيد اسمه المبسط أو "" . container: يقبل vector
string baseType(const string& text) {
    string plain;
    for (const string& w : words(text)) {
        if (w == "const" || w == "volatile" || w == "inline" || w == "constexpr" || w == "virtual" ||
            w == "extern" || w == "explicit" || w == "friend" || w == "\"") continue;
        if (w == "std" || w == ":") continue;
        if (!plain.empty() && isWord(plain.back()) && isWord(w[0])) plain += ' ';
        plain += w;
    }
    static const set<string> scalars = {
        "bool", "char", "signed char", "unsigned char", "short", "unsigned short", "short int", "int", "signed",
        "signed int", "unsigned", "unsigned int", "long", "long int", "unsigned long", "long long", "long long int",
        "unsigned long long", "size_t", "int8_t", "int16_t", "int32_t", "int64_t", "uint8_t", "uint16_t",
        "uint32_t", "uint64_t", "float", "double", "long double", "string", "void"};
    if (scalars.count(plain)) return plain;
    if (plain.rfind("vector<", 0) == 0 && plain.back() == '>') {
        string inner = baseType(plain.substr(7, plain.size() - 8));
        return inner.empty() || inner == "void" ? "" : "vector<" + inner + ">";
    }
    return "";
}

// معامل واحد: false إذا كان نوعه غير مدعوم
bool parameter(string text, size_t index, bool cpp, Param& p) {
    size_t equals = text.find('=');
    if (equals != string::npos) {
        p.fallback = trim(text.substr(equals + 1));
        if (!isLiteral(p.fallback)) p.fallback = "";
        text = text.substr(0, equals);
    }
    text = trim(text);
    bool array = false;
    if (!text.empty() && text.back() == ']') {
        size_t open = text.rfind('[');
        if (open == string::npos || text.find('[') != open) return false;
        text = trim(text.substr(0, open));
        array = true;
    }
    int stars = 0;
    bool reference = false;
    string rest;
    for (char c : text) {
        if (c == '*') { stars++; rest += ' '; }
        else if (c == '&') { if (reference) return false; reference = true; rest += ' '; }
        else rest += c;
    }
    vector<string> w = words(rest);
    bool constant = find(w.begin(), w.end(), "const") != w.end();
    if (baseType(rest).empty()) {                       // آخر كلمة هي اسم المعامل
        size_t end = rest.find_last_not_of(" \t\r\n");
        if (end == string::npos) return false;
        size_t start = end;
        while (start > 0 && isWord(rest[start - 1])) start--;
        p.name = rest.substr(start, end - start + 1);
        rest = rest.substr(0, start);
    }
    p.type = baseType(rest);
    if (p.name.empty()) p.name = "a" + to_string(index);
    if (p.type.empty() || stars > 1 || (stars && array)) return false;
    if (stars && p.type == "char") {                     // char* نص
        p.type = "cstring";
        return !reference;
    }
    if (stars || array) {                                // مصفوفة: قائمة في Pristern
        if (p.type == "void" || p.type == "bool" || p.type == "string" || p.type == "char" || p.type.rfind("vector", 0) == 0)
            return false;
        p.pointer = true;
        p.writeBack = !constant;
        return !reference;
    }
    if (p.type == "void") return false;
    if (reference && !constant) {
        if (p.type.rfind("vector", 0) != 0) return false;   // لا يمكن تعديل عدد أو نص في مكانه
        p.writeBack = true;
    }
    return cpp || (p.type != "string" && p.type.rfind("vector", 0) != 0 && !reference);
}

// يقسم عند الفاصلة خارج الأقواس
vector<string> splitList(const string& s) {
    vector<string> out;
    string part;
    int depth = 0;
    for (char c : s) {
        if (c == '<' || c == '(' || c == '{' || c == '[') depth++;
        if (c == '>' || c == ')' || c == '}' || c == ']') depth--;
        if (c == ',' && depth == 0) { out.push_back(part); part.clear(); }
        else part += c;
    }
    if (!trim(part).empty()) out.push_back(part);
    return out;
}

// سطر تعريف دالة: "int add(int a, int b)". owner اسم الصنف إن وجد
bool signature(const string& header, const string& owner, bool cpp, Func& f) {
    size_t open = header.find('(');
    if (open == string::npos) return false;
    int depth = 0;
    size_t close = open;
    for (; close < header.size(); close++) {
        if (header[close] == '(') depth++;
        if (header[close] == ')' && --depth == 0) break;
    }
    if (close == header.size()) return false;
    string before = trim(header.substr(0, open)), after = trim(header.substr(close + 1));
    size_t start = before.size();
    while (start > 0 && isWord(before[start - 1])) start--;
    f.name = before.substr(start);
    string type = trim(before.substr(0, start));
    f.owner = owner;
    if (f.name.empty() || isdigit((unsigned char)f.name[0])) return false;
    if (type.find("::") != string::npos && baseType(type).empty()) return false;
    if (!type.empty() && (type.back() == ':' || type.back() == '~')) return false;
    vector<string> typeWords = words(type);
    for (const string& w : typeWords)
        if (w == "static" || w == "operator" || w == "template" || w == "typedef" || w == "=" || w == "return" ||
            (!cpp && w == "inline")) return false;
    if (after.find("delete") != string::npos || (after.find('=') != string::npos && after.find("default") == string::npos)) return false;
    f.constructor = !owner.empty() && f.name == owner;
    if (f.constructor) {
        if (!baseType(type).empty()) return false;
    } else {
        int stars = 0;
        string rest;
        for (char c : type) {
            if (c == '*') stars++;
            else if (c != '&') rest += c;
        }
        f.result = baseType(rest);
        if (stars == 1 && f.result == "char") f.result = "cstring";
        else if (stars || f.result.empty()) return false;
    }
    string inside = trim(header.substr(open + 1, close - open - 1));
    if (inside == "void") inside = "";
    size_t index = 0;
    for (const string& part : splitList(inside)) {
        Param p;
        if (trim(part) == "..." || !parameter(part, index++, cpp, p)) return false;
        f.params.push_back(p);
    }
    return true;
}

bool startsWord(const string& s, const string& w) {
    return s.compare(0, w.size(), w) == 0 && (s.size() == w.size() || !isWord(s[w.size()]));
}

// يقرأ مستوى واحدا: الملف كله، أو داخل صنف
void scan(const string& s, const string& owner, bool isPublic, bool cpp, Module& module, set<string>& taken) {
    string header;
    bool constructorSeen = false, abstractClass = false;
    auto add = [&](const Func& f) {
        string key = f.owner + "::" + f.name;
        if (f.name == "main" || f.name == "init" || taken.count(key)) return;     // أول تعريف فقط عند التكرار
        taken.insert(key);
        module.funcs.push_back(f);
    };
    int parens = 0;
    for (size_t i = 0; i < s.size(); i++) {
        char c = s[i];
        if (c == '"' || c == '\'') {
            header += c;
            for (i++; i < s.size() && s[i] != c; i++) { if (s[i] == '\\') header += s[i++]; header += s[i]; }
            header += c;
            continue;
        }
        if (c == '(') parens++;
        if (c == ')') parens--;
        if (c == ':' && !owner.empty()) {                 // public: private: protected:
            string h = trim(header);
            if (h == "public" || h == "private" || h == "protected") { isPublic = h == "public"; header.clear(); continue; }
        }
        if (c == ';' && parens <= 0) {
            string h = trim(header);
            header.clear();
            for (size_t at = h.find("__declspec"); at != string::npos; at = h.find("__declspec")) {
                size_t end = h.find(')', at);
                h.erase(at, end == string::npos ? string::npos : end + 1 - at);
                h = trim(h);
            }
            if (h.empty() || startsWord(h, "using") || startsWord(h, "typedef") || startsWord(h, "template")) continue;
            if (!owner.empty()) {
                if (h.find("virtual") != string::npos && trim(h.substr(h.rfind('=') + 1)) == "0") abstractClass = true;
                Func f;
                if (startsWord(h, owner) || h.find(" " + owner + "(") != string::npos) constructorSeen = true;
                if (isPublic && signature(h, owner, cpp, f)) add(f);
            } else {
                vector<string> w = words(h);
                size_t equals = h.find('=');
                if (equals != string::npos && (startsWord(h, "const") || startsWord(h, "constexpr") || startsWord(h, "static"))) {
                    string value = trim(h.substr(equals + 1)), left = trim(h.substr(0, equals));
                    size_t start = left.size();
                    while (start > 0 && isWord(left[start - 1])) start--;
                    if (find(w.begin(), w.end(), "const") + 0 != w.end() || startsWord(h, "constexpr"))
                        if (isLiteral(value) && start < left.size()) module.constants.push_back({left.substr(start), value});
                } else if (module.header) {          // في ملف الترويسة: التصريح يكفي
                    Func f;
                    if (signature(h, "", cpp, f)) add(f);
                }
            }
            continue;
        }
        if (c == '{' && parens <= 0) {
            string h = trim(header);
            if (startsWord(h, "extern") && h.find('"') != string::npos && h.find('(') == string::npos) {
                header.clear();                              // extern "C" { : نقرأ ما بداخله
                continue;
            }
            size_t end = closing(s, i);
            bool isClass = startsWord(h, "class"), isStruct = startsWord(h, "struct");
            if (cpp && owner.empty() && (isClass || isStruct) && h.find('(') == string::npos) {
                vector<string> w = words(h);
                if (w.size() > 1 && isWord(w[1][0])) {
                    size_t before = module.funcs.size();
                    scan(s.substr(i + 1, end - i - 1), w[1], isStruct, cpp, module, taken);
                    bool usable = false;
                    for (size_t k = before; k < module.funcs.size(); k++) usable = true;
                    if (usable) module.classes.push_back(w[1]);
                }
            } else if (!startsWord(h, "template") && !startsWord(h, "namespace") && !startsWord(h, "enum")) {
                Func f;
                if (!owner.empty() && (startsWord(h, owner) || h.find(" " + owner + "(") != string::npos))
                    constructorSeen = true;
                // قائمة تهيئة المنشئ بعد : لا تدخل في التوقيع
                if (isPublic && signature(h, owner, cpp, f)) add(f);
            }
            i = end;
            // بعد تعريف صنف أو enum تأتي ; أو اسم متغير
            header.clear();
            continue;
        }
        header += c;
    }
    if (!owner.empty()) {
        if (abstractClass)
            module.funcs.erase(remove_if(module.funcs.begin(), module.funcs.end(),
                [&](const Func& f) { return f.owner == owner && f.constructor; }), module.funcs.end());
        else if (!constructorSeen) {
            bool any = false;
            for (const Func& f : module.funcs) if (f.owner == owner) any = true;
            if (any) { Func f; f.owner = f.name = owner; f.constructor = true; add(f); }
        }
    }
}

// ---------- توليد الغلاف C++ ----------
const char* runtime = R"PR(
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>
namespace pr {
using ull = unsigned long long;
struct Reader {
    const char* p; const char* end;
    void need(size_t n) { if ((size_t)(end - p) < n) throw std::runtime_error("bad arguments"); }
    char tag() { need(1); return *p++; }
    long long number() { need(8); long long v; std::memcpy(&v, p, 8); p += 8; return v; }
    double real() { need(8); double v; std::memcpy(&v, p, 8); p += 8; return v; }
};
inline void put(std::string& o, long long v) { o.append((const char*)&v, 8); }
template <class T> struct IsVector : std::false_type {};
template <class T> struct IsVector<std::vector<T>> : std::true_type { using item = T; };
template <class T> T get(Reader& r) {
    char t = r.tag();
    if constexpr (std::is_same_v<T, bool>) {
        if (t == 'i' || t == 'b') return r.number() != 0;
        if (t == 'd') return r.real() != 0;
        throw std::runtime_error("expected True or False");
    } else if constexpr (std::is_same_v<T, char>) {
        if (t != 's' || r.number() != 1) throw std::runtime_error("expected one English character");
        r.need(1); return *r.p++;
    } else if constexpr (std::is_integral_v<T>) {
        if (t != 'i' && t != 'b') throw std::runtime_error("expected a whole number");
        long long v = r.number();
        T out = (T)v;
        if ((long long)out != v || (std::is_unsigned_v<T> && v < 0)) throw std::runtime_error("number too large");
        return out;
    } else if constexpr (std::is_floating_point_v<T>) {
        if (t == 'i' || t == 'b') return (T)r.number();
        if (t == 'd') return (T)r.real();
        throw std::runtime_error("expected a number");
    } else if constexpr (std::is_same_v<T, std::string>) {
        if (t != 's') throw std::runtime_error("expected a text");
        size_t n = (size_t)r.number(); r.need(n);
        std::string s(r.p, n); r.p += n; return s;
    } else {
        if (t != 'l') throw std::runtime_error("expected a list");
        long long n = r.number(); T out;
        for (long long k = 0; k < n; k++) out.push_back(get<typename IsVector<T>::item>(r));
        return out;
    }
}
inline void send(std::string& o, const std::string& s) { o += 's'; put(o, (long long)s.size()); o += s; }
inline void send(std::string& o, const char* s) { send(o, std::string(s ? s : "")); }
template <class T> void send(std::string& o, const T& v) {
    if constexpr (std::is_same_v<T, bool>) { o += 'b'; put(o, v ? 1 : 0); }
    else if constexpr (std::is_same_v<T, char>) send(o, std::string(1, v));
    else if constexpr (std::is_integral_v<T>) {
        if (std::is_unsigned_v<T> && (ull)v > 9000000000000000000ULL) throw std::runtime_error("number too large");
        o += 'i'; put(o, (long long)v);
    } else if constexpr (std::is_floating_point_v<T>) {
        double d = (double)v; o += 'd'; o.append((const char*)&d, 8);
    } else if constexpr (std::is_same_v<T, std::string>) send(o, v);
    else {
        o += 'l'; put(o, (long long)v.size());
        for (const auto& x : v) send(o, static_cast<const typename IsVector<T>::item&>(x));
    }
}
template <class T> T* object(std::vector<T*>& all, Reader& r) {
    long long k = get<long long>(r);
    if (k < 0 || k >= (long long)all.size()) throw std::runtime_error("unknown object");
    return all[(size_t)k];
}
}
)PR";

string wrapper(const Module& module, const string& source, bool cpp, const string& manifest, bool wrapC) {
    string out = runtime;
    if (module.header) out += (wrapC ? "extern \"C\" {\n#include \"" + source + "\"\n}\n" : "#include \"" + source + "\"\n");
    else if (cpp) out += "#define main pristern_user_main\n#include \"" + source + "\"\n#undef main\n";
    else {
        out += "extern \"C\" {\n";
        for (const Func& f : module.funcs) {
            out += (f.result == "cstring" ? "const char*" : f.result) + " " + f.name + "(";
            for (size_t k = 0; k < f.params.size(); k++) {
                const Param& p = f.params[k];
                out += (k ? ", " : "") + (p.type == "cstring" ? string("char*") : p.type) + (p.pointer ? "*" : "");
            }
            out += ");\n";
        }
        out += "}\n";
    }
    for (const string& c : module.classes) out += "static std::vector<" + c + "*> pr_all_" + c + ";\n";
    out += "static std::string pr_run(int pr_fn, pr::Reader& pr_r) {\n    std::string pr_o, pr_m;\n    switch (pr_fn) {\n";
    for (size_t n = 0; n < module.funcs.size(); n++) {
        const Func& f = module.funcs[n];
        out += "    case " + to_string(n) + ": {\n";
        if (!f.owner.empty() && !f.constructor)
            out += "        auto* pr_self = pr::object(pr_all_" + f.owner + ", pr_r);\n";
        string call;
        for (size_t k = 0; k < f.params.size(); k++) {
            const Param& p = f.params[k];
            string v = "pr_a" + to_string(k);
            string type = p.type == "cstring" ? "std::string" : p.type.rfind("vector", 0) == 0 ? p.type : p.type;
            for (size_t at = type.find("vector<"); at != string::npos; at = type.find("vector<", at + 12)) type.insert(at, "std::");
            for (size_t at = type.find("string"); at != string::npos; at = type.find("string", at + 11))
                if (at < 5 || type.compare(at - 5, 5, "std::")) type.insert(at, "std::");
            if (p.pointer) type = "std::vector<" + type + ">";
            out += "        " + type + " " + v + " = pr::get<" + type + ">(pr_r);\n";
            call += (k ? ", " : "") + (p.pointer ? v + ".data()" : p.type == "cstring" ? "&" + v + "[0]" : v);
        }
        if (f.constructor) {
            out += "        pr_all_" + f.owner + ".push_back(new " + f.owner + (f.params.empty() ? "" : "(" + call + ")") + ");\n";
            out += "        pr::send(pr_o, (long long)pr_all_" + f.owner + ".size() - 1);\n";
        } else {
            string expression = (f.owner.empty() ? "" : "pr_self->") + f.name + "(" + call + ")";
            if (f.result == "void") out += "        " + expression + ";\n        pr_o += 'n';\n";
            else out += "        pr::send(pr_o, " + expression + ");\n";
        }
        for (size_t k = 0; k < f.params.size(); k++)
            if (f.params[k].writeBack)
                out += "        pr_m += 'm'; pr::put(pr_m, " + to_string(k + (!f.owner.empty() && !f.constructor ? 1 : 0)) + "); pr::send(pr_m, pr_a" + to_string(k) + ");\n";
        out += "        break;\n    }\n";
    }
    out += "    default: throw std::runtime_error(\"unknown function\");\n    }\n    return pr_o + pr_m;\n}\n";
    out += "#ifdef _WIN32\n#define PR_EXPORT extern \"C\" __declspec(dllexport)\n#else\n#define PR_EXPORT extern \"C\"\n#endif\n";
    string literal;
    size_t pieces = 0;
    for (unsigned char ch : manifest) {
        if (++pieces % 2000 == 0) literal += "\"\n\"";
        char b[8];
        if (ch >= 32 && ch < 127 && ch != '"' && ch != '\\' && ch != '?') literal += (char)ch;
        else { snprintf(b, sizeof b, "\\%03o", ch); literal += b; }
    }
    out += "PR_EXPORT const char* pr_manifest() { return \"" + literal + "\"; }\n";
    out += R"PR(PR_EXPORT const char* pr_call(int fn, const char* in, unsigned long long n, unsigned long long* size) {
    static std::string out;
    try {
        pr::Reader r{in, in + n};
        out = pr_run(fn, r);
    } catch (const std::exception& e) {
        out = "e"; out += e.what();
    } catch (...) {
        out = "e"; out += "the C++ code threw an error";
    }
    std::cout.flush();
    std::fflush(stdout);
    *size = out.size();
    return out.data();
}
)PR";
    return out;
}

// أسماء Pristern المحجوزة لا تصلح للمعاملات
string safeParam(const string& n) {
    static const set<string> reserved = {"let", "def", "class", "if", "elif", "else", "for", "while", "in", "and", "or",
        "not", "True", "False", "None", "return", "break", "continue", "import", "from", "try", "except", "raise",
        "finally", "lambda", "pass", "with", "as", "is", "global", "self", "len", "ptprint", "str", "int", "float"};
    return reserved.count(n) || n.rfind("_ffi", 0) == 0 ? "p_" + n : n;
}

// وصف المكتبة: شيفرة Pristern التي تعرف دوالها (@n@ مكان رقم الدالة الأول)
string pristernCode(const Module& module) {
    auto body = [&](const Func& f, size_t n, const string& indent, bool method) {
        string head, list = method && !f.constructor ? "self._h" : "";
        bool optional = true;
        vector<string> parts(f.params.size());
        for (size_t k = f.params.size(); k-- > 0;) {
            const Param& p = f.params[k];
            optional = optional && !p.fallback.empty();
            parts[k] = safeParam(p.name) + (optional ? "=" + asPristern(p.fallback) : "");
        }
        for (size_t k = 0; k < f.params.size(); k++) {
            head += (head.empty() && !method ? "" : ", ") + parts[k];
            list += (list.empty() ? "" : ", ") + safeParam(f.params[k].name);
        }
        string name = f.constructor ? "init" : f.name;
        string out = indent + "def " + name + "(" + (method ? "self" : "") + head + "):\n";
        string call = "_ffi_call(@" + to_string(n) + "@, [" + list + "])";
        if (f.constructor) out += indent + "    self._h = " + call + "\n";
        else if (f.result == "void") out += indent + "    let _ffi_done = " + call + "\n";
        else out += indent + "    return " + call + "\n";
        return out;
    };
    string out;
    for (const auto& c : module.constants) out += "let " + c.first + " = " + asPristern(c.second) + "\n";
    for (size_t n = 0; n < module.funcs.size(); n++)
        if (module.funcs[n].owner.empty()) out += body(module.funcs[n], n, "", false);
    for (const string& c : module.classes) {
        out += "class " + c + ":\n";
        bool constructor = false;
        for (size_t n = 0; n < module.funcs.size(); n++)
            if (module.funcs[n].owner == c) {
                constructor = constructor || module.funcs[n].constructor;
                out += body(module.funcs[n], n, "    ", true);
            }
        if (!constructor) out += "    def init(self):\n        error(\"" + c + " cannot be created\")\n";
    }
    return out;
}

string slurp(const fs::path& p) {
    ifstream file(p, ios::binary);
    if (!file) throw runtime_error("cannot open file " + p.u8string());
    return string(istreambuf_iterator<char>(file), istreambuf_iterator<char>());
}

// ملفات ‎#include "x" من مجلد المصدر، تدخل في البصمة وتنسخ للترجمة
void localIncludes(const fs::path& folder, const string& text, vector<string>& found) {
    for (size_t at = text.find("#include"); at != string::npos; at = text.find("#include", at + 8)) {
        size_t a = text.find_first_not_of(" \t", at + 8);
        if (a == string::npos || text[a] != '"') continue;
        size_t b = text.find('"', a + 1);
        if (b == string::npos) continue;
        string name = text.substr(a + 1, b - a - 1);
        error_code failed;
        if (name.find("..") != string::npos || fs::path(name).is_absolute() || find(found.begin(), found.end(), name) != found.end() ||
            !fs::is_regular_file(folder / fs::u8path(name), failed) || found.size() > 100) continue;
        found.push_back(name);
        localIncludes(folder, slurp(folder / fs::u8path(name)), found);
    }
}

fs::path findTool(const string& name) {
    // المترجم المرفق مع Pristern أولا، ثم ما في PATH
    vector<fs::path> folders;
    for (const fs::path& own : {envPath("PRISTERN_COMPILER"), selfPath().parent_path() / "compiler" / "bin"})
        if (!own.empty()) folders.push_back(own);
#ifdef _WIN32
    if (!envPath("LOCALAPPDATA").empty())
        folders.push_back(envPath("LOCALAPPDATA") / "Programs" / "Pristern" / "compiler" / "bin");
    const char separator = ';';
    const string file = name + ".exe";
#else
    const char separator = ':';
    const string file = name;
#endif
    const char* path = getenv("PATH");
    string all = path ? path : "", part;
    istringstream parts(all);
    while (getline(parts, part, separator)) if (!part.empty()) folders.push_back(fs::path(part));
#ifdef _WIN32
    for (const char* known : {"C:\\msys64\\ucrt64\\bin", "C:\\msys64\\mingw64\\bin", "C:\\mingw64\\bin", "C:\\MinGW\\bin",
                              "C:\\TDM-GCC-64\\bin"}) folders.push_back(known);
#endif
    for (const fs::path& folder : folders) {
        error_code failed;
        if (folder.is_absolute() && fs::is_regular_file(folder / file, failed)) return folder / file;
    }
    return fs::path();
}

// ينفذ أمر الترجمة ويحفظ رسائله في log
int compile(const fs::path& tool, const vector<fs::path>& args, const fs::path& log) {
#ifdef _WIN32
    wstring line = L"\"\"" + tool.wstring() + L"\"";
    for (const fs::path& a : args) line += L" \"" + a.wstring() + L"\"";
    line += L" > \"" + log.wstring() + L"\" 2>&1\"";
    // مجلد المترجم في PATH حتى يجد أدواته
    wstring old = _wgetenv(L"PATH") ? _wgetenv(L"PATH") : L"";
    _wputenv((L"PATH=" + tool.parent_path().wstring() + L";" + old).c_str());
    int status = _wsystem(line.c_str());
    _wputenv((L"PATH=" + old).c_str());
    return status;
#else
    auto quote = [](const string& s) {
        string r = "'";
        for (char c : s) { if (c == '\'') r += "'\\''"; else r += c; }
        return r + "'";
    };
    string line = quote(tool.string());
    for (const fs::path& a : args) line += " " + quote(a.string());
    line += " > " + quote(log.string()) + " 2>&1";
    return system(line.c_str());
#endif
}

// المكتبة المبنية المرافقة لملف ترويسة
fs::path companion(const fs::path& folder, const string& name) {
#ifdef _WIN32
    for (const string& file : {name + ".lib", "lib" + name + ".dll.a", "lib" + name + ".a", name + ".dll", "lib" + name + ".dll"}) {
#else
    for (const string& file : {"lib" + name + ".so", name + ".so", "lib" + name + ".a"}) {
#endif
        error_code failed;
        if (fs::is_regular_file(folder / fs::u8path(file), failed)) return folder / fs::u8path(file);
    }
    return fs::path();
}

// مترجم Visual Studio إن لم يوجد g++
int compileMicrosoft(const fs::path& work, const fs::path& csource, const fs::path& library, const fs::path& built,
                     const fs::path& log) {
#ifdef _WIN32
    fs::path finder = envPath("ProgramFiles(x86)") / "Microsoft Visual Studio" / "Installer" / "vswhere.exe";
    error_code failed;
    if (fs::is_regular_file(finder, failed) &&
        !compile(finder, {"-latest", "-products", "*", "-requires", "Microsoft.VisualStudio.Component.VC.Tools.x86.x64",
                          "-property", "installationPath", "-utf8"}, work / "vs.txt")) {
        ifstream found(work / "vs.txt");
        string root;
        getline(found, root);
        root = trim(root);
        fs::path setup = fs::u8path(root) / "VC" / "Auxiliary" / "Build" / "vcvars64.bat";
        if (!root.empty() && fs::is_regular_file(setup, failed)) {
            wstring line = L"@echo off\r\ncall \"" + setup.wstring() + L"\" >nul\r\ncd /d \"%~dp0\"\r\n"
                           L"cl /nologo /EHsc /std:c++17 /O2 /LD /MT /Dmain=pristern_user_main ";
            // main يعاد تعريفه لكود المستخدم فقط، والغلاف لا يعرف main
            if (!csource.empty()) line += L"\"" + csource.filename().wstring() + L"\" ";
            line += L"wrapper.cpp ";
            if (!library.empty()) {
                fs::path import = library;
                if (import.extension() == ".dll") import.replace_extension(".lib");
                line += L"\"" + fs::absolute(import).wstring() + L"\" ";
            }
            line += L"/Fe:\"" + built.filename().wstring() + L"\"\r\n";
            int size = pristernNarrow(65001, 0, line.c_str(), -1, nullptr, 0, nullptr, nullptr);
            string text(size > 0 ? size - 1 : 0, '\0');
            if (size > 0) pristernNarrow(65001, 0, line.c_str(), -1, &text[0], size, nullptr, nullptr);
            ofstream(work / "build.bat", ios::binary) << "@chcp 65001 >nul\r\n" << text;
            wstring run = L"\"\"" + (work / "build.bat").wstring() + L"\" > \"" + log.wstring() + L"\" 2>&1\"";
            return _wsystem(run.c_str());
        }
    }
#else
    (void)work; (void)csource; (void)library; (void)built; (void)log;
#endif
    throw runtime_error("importing C/C++ needs a compiler: install Pristern with PristernSetupCpp.exe (it includes one)");
}

struct Library {
    const char* (*call)(int, const char*, unsigned long long, unsigned long long*) = nullptr;
    int id = 0;
};
vector<Library> functions;                      // رقم الدالة العام -> المكتبة ورقمها داخلها

void* openLibrary(const fs::path& p) {
#ifdef _WIN32
    // 8: يبحث عن المكتبات التابعة بجانب المكتبة نفسها
    return pristernLoadLibraryEx(fs::absolute(p).wstring().c_str(), nullptr, 8);
#else
    return dlopen(fs::absolute(p).string().c_str(), RTLD_NOW);
#endif
}
void* symbol(void* library, const char* name) {
#ifdef _WIN32
    return pristernFindSymbol(library, name);
#else
    return dlsym(library, name);
#endif
}

bool hasMark(const fs::path& p, const string& mark) {
    error_code failed;
    return fs::is_regular_file(p, failed) && slurp(p).find(mark) != string::npos;
}

// يعيد مسار المكتبة المبنية، ويترجم المصدر إن تغير
fs::path ensureBuilt(const string& name, const fs::path& source) {
    fs::path folder = source.parent_path().empty() ? fs::path(".") : source.parent_path();
    fs::path ready = folder / fs::u8path(name + cmoduleSuffix);
    string extension = source.extension().string();
    bool header = extension == ".h" || extension == ".hpp";
    if (!header && extension != ".c" && extension != ".cpp" && extension != ".cc") return source;   // مكتبة جاهزة
    string text = slurp(source);
    bool cpp = header ? extension == ".hpp" || text.find("class ") != string::npos : extension != ".c";
    bool wrapC = header && extension == ".h" && text.find("extern \"C\"") == string::npos &&
                 text.find("class ") == string::npos;
    fs::path library = header ? companion(folder, name) : fs::path();
    vector<string> includes;
    localIncludes(folder, text, includes);
    unsigned long long hash = 1469598103934665603ULL;
    auto mix = [&](const string& s) { for (unsigned char c : s) { hash ^= c; hash *= 1099511628211ULL; } };
    mix(version); mix(extension); mix(text);
    for (const string& i : includes) { mix(i); mix(slurp(folder / fs::u8path(i))); }
    if (!library.empty()) mix(slurp(library));
    char hex[20];
    snprintf(hex, sizeof hex, "%016llx", hash);
    string mark = string("PRMANIFEST ") + hex;
    fs::path work = fs::temp_directory_path() / (string("pristern_c_") + hex);
    fs::path cached = work / ("module" + string(cmoduleSuffix));
    if (hasMark(ready, mark)) return ready;
    if (hasMark(cached, mark)) return cached;

    Module module;
    module.header = header;
    set<string> taken;
    scan(clean(text, module), "", true, cpp, module, taken);
    if (module.funcs.empty() && module.constants.empty())
        throw runtime_error("no usable functions were found in " + source.filename().u8string());
    fs::create_directories(work);
    for (const string& i : includes) {
        fs::path to = work / fs::u8path(i);
        fs::create_directories(to.parent_path());
        fs::copy_file(folder / fs::u8path(i), to, fs::copy_options::overwrite_existing);
    }
    string copy = "module_source" + extension;
    ofstream(work / copy, ios::binary) << text;
    string manifest = mark + "\n" + pristernCode(module);
    ofstream(work / "wrapper.cpp", ios::binary) << wrapper(module, copy, cpp, manifest, wrapC);

    fs::path log = work / "build.log", built = work / ("new" + string(cmoduleSuffix));
    fs::path chosen = envPath("PRISTERN_CXX"), compiler;
    bool microsoft = chosen == fs::path("msvc");
    if (!microsoft) {
        compiler = chosen;
        if (compiler.empty()) compiler = findTool("g++");
        if (compiler.empty()) compiler = findTool("clang++");
    }
    int status = 0;
    if (compiler.empty()) {
        status = compileMicrosoft(work, extension == ".c" ? work / copy : fs::path(), library, built, log);
    } else {
        vector<fs::path> args = {"-O2", "-std=c++17", "-shared"};
#ifdef _WIN32
        args.push_back("-static");             // حتى لا تحتاج المكتبة إلى ملفات المترجم
#else
        args.push_back("-fPIC");
        if (!library.empty()) args.push_back("-Wl,-rpath," + fs::absolute(folder).string());
#endif
        args.push_back(work / "wrapper.cpp");
        if (extension == ".c") {
            fs::path gcc = compiler.parent_path() /
                (compiler.filename().string().find("clang") != string::npos ? "clang" : "gcc");
#ifdef _WIN32
            gcc += ".exe";
#endif
            vector<fs::path> c = {"-O2", "-c", "-Dmain=pristern_user_main", work / copy, "-o", work / "module_source.o"};
#ifndef _WIN32
            c.push_back("-fPIC");
#endif
            status = compile(gcc, c, log);
            args.push_back(work / "module_source.o");
        }
        if (!status) {
            if (!library.empty()) args.push_back(fs::absolute(library));
            args.push_back("-o");
            args.push_back(built);
            status = compile(compiler, args, log);
        }
    }
    if (status) {
        string report = slurp(log), shown;
        istringstream lines(report);
        string line;
        int count = 0;
        while (count < 8 && getline(lines, line))
            if (line.find("error") != string::npos) { shown += "\n" + line; count++; }
        if (shown.empty()) shown = "\n" + report.substr(0, 600);
        if (header && library.empty())
            shown += "\n(a header needs its library next to it: " + name + ".dll, " + name + ".lib or lib" + name + ".a)";
        throw runtime_error("cannot compile " + source.filename().u8string() + ":" + shown);
    }
    fs::rename(built, cached);
    error_code failed;
    fs::copy_file(cached, ready, fs::copy_options::overwrite_existing, failed);   // بجانب المصدر إن أمكن
    return failed ? cached : ready;
}

// يبني إن لزم، ويحمل المكتبة، ويعيد شيفرة Pristern الخاصة بها
string load(const string& name, const fs::path& source) {
    fs::path file;
    try { file = ensureBuilt(name, source); }
    catch (const fs::filesystem_error& e) { throw runtime_error("cannot build " + name + ": " + e.code().message()); }
    void* library = openLibrary(file);
    if (!library) throw runtime_error("cannot load " + file.filename().u8string() + " (the compiler must build 64-bit programs)");
    auto manifest = reinterpret_cast<const char* (*)()>(symbol(library, "pr_manifest"));
    Library one;
    one.call = reinterpret_cast<decltype(one.call)>(symbol(library, "pr_call"));
    if (!manifest || !one.call) throw runtime_error(file.filename().u8string() + " is not a Pristern module");
    string text = manifest();
    text = text.substr(text.find('\n') + 1);
    int base = (int)functions.size(), highest = -1;
    string code;
    for (size_t i = 0; i < text.size(); i++) {
        if (text[i] == '@') {
            size_t end = text.find('@', i + 1);
            if (end != string::npos && end > i + 1 && text.find_first_not_of("0123456789", i + 1) == end) {
                int n = stoi(text.substr(i + 1, end - i - 1));
                highest = max(highest, n);
                code += to_string(base + n);
                i = end;
                continue;
            }
        }
        code += text[i];
    }
    for (int n = 0; n <= highest; n++) { Library f = one; f.id = n; functions.push_back(f); }
    return code;
}

void encode(string& out, const Value& v, int depth) {
    auto put = [&](long long n) { out.append((const char*)&n, 8); };
    if (depth > 10) throw runtime_error("the list is too deep");
    if (v.type == Value::NUMBER) { out += 'i'; put(v.number); }
    else if (v.type == Value::BOOL) { out += 'b'; put(v.number); }
    else if (v.type == Value::REAL) { out += 'd'; double d = v.real; out.append((const char*)&d, 8); }
    else if (v.type == Value::TEXT) { out += 's'; put((long long)v.text.size()); out += v.text; }
    else if (v.type == Value::LIST) {
        out += 'l'; put((long long)v.items->size());
        for (const Value& x : *v.items) encode(out, x, depth + 1);
    } else throw runtime_error("C/C++ functions take numbers, texts and lists only");
}

Value decode(const string& s, size_t& at) {
    auto take = [&](size_t n) {
        if (at + n > s.size()) throw runtime_error("bad answer from the module");
        const char* p = s.data() + at;
        at += n;
        return p;
    };
    auto number = [&]() { long long n; memcpy(&n, take(8), 8); return n; };
    char tag = *take(1);
    if (tag == 'n') return Value();
    if (tag == 'i') return Value(number());
    if (tag == 'b') return Value::Bool(number() != 0);
    if (tag == 'd') { double d; memcpy(&d, take(8), 8); return Value::Real(d); }
    if (tag == 's') { size_t n = (size_t)number(); const char* p = take(n); return Value(string(p, n)); }
    if (tag != 'l') throw runtime_error("bad answer from the module");
    long long count = number();
    vector<Value> items;
    for (long long k = 0; k < count; k++) items.push_back(decode(s, at));
    return Value::List(items);
}
}  // namespace cmod

Value cmoduleCall(const vector<Value>& a) {
    long long n = a[0].asNumber();
    if (n < 0 || n >= (long long)cmod::functions.size() || a[1].type != Value::LIST) throw runtime_error("unknown function");
    const cmod::Library& f = cmod::functions[(size_t)n];
    string in;
    for (const Value& v : *a[1].items) cmod::encode(in, v, 0);
    cout << flush;
    unsigned long long size = 0;
    const char* out = f.call(f.id, in.data(), in.size(), &size);
    string answer(out, (size_t)size);
    if (!answer.empty() && answer[0] == 'e') throw runtime_error(answer.substr(1));
    size_t at = 0;
    Value result = cmod::decode(answer, at);
    while (at < answer.size() && answer[at] == 'm') {       // قوائم عدلها كود C: تعدل في مكانها
        at++;
        long long index;
        memcpy(&index, answer.data() + at, 8);
        at += 8;
        Value changed = cmod::decode(answer, at);
        vector<Value>& given = *a[1].items;        // موضع المعامل في قائمة الاستدعاء
        if (index >= 0 && (size_t)index < given.size() && given[index].type == Value::LIST && !given[index].frozen)
            *given[index].items = *changed.items;
    }
    return result;
}

// أول مكان فيه name.cpp أو name.c أو المكتبة المبنية
filesystem::path findCModule(const string& name, const filesystem::path& local = filesystem::path()) {
    vector<filesystem::path> folders = libraryFolders(local);
    folders.push_back(selfPath().parent_path());
    for (const filesystem::path& folder : folders)
        for (const string& suffix : {string(".cpp"), string(".cc"), string(".c"), string(".hpp"), string(".h"), string(cmoduleSuffix)}) {
            filesystem::path p = (folder.empty() ? filesystem::path(".") : folder) / filesystem::u8path(name + suffix);
            error_code failed;
            if (filesystem::is_regular_file(p, failed)) return p;
        }
    return filesystem::path();
}
