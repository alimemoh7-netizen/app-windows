// جزء من مفسر Pristern، يُضمّن من pristern.cpp
// ---------- أساس مكتبات struct و pickle و decimal و xml و subprocess ----------
#ifdef _WIN32
#include <process.h>
#include <io.h>
#include <fcntl.h>
#else
#include <sys/wait.h>
#include <unistd.h>
#endif

#include <climits>

Value compressCall(const string&, const vector<Value>&);   // في p_compress.hpp
Value netCall(const string&, const vector<Value>&);        // في p_net.hpp
Value ppmCall(const string&, const vector<Value>&);   // في p_tools.hpp

namespace formats {

// ----- البايتات قائمة أعداد من 0 إلى 255 -----
Value byteList(const string& s) {
    vector<Value> out;
    for (unsigned char c : s) out.push_back(Value((long long)c));
    return Value::List(out);
}
string bytesOf(const Value& v) {
    if (v.type != Value::LIST) throw runtime_error("bytes are a list of numbers from 0 to 255");
    string out;
    for (const Value& x : *v.items) {
        long long n = x.asNumber();
        if (n < 0 || n > 255) throw runtime_error("a byte must be from 0 to 255");
        out += (char)n;
    }
    return out;
}
Value tupleValue(const vector<Value>& v) { Value r = Value::List(v); r.frozen = true; return r; }

// ----- struct -----
int sizeOf(char code, bool native) {
    switch (code) {
        case 'x': case 'b': case 'B': case '?': case 's': return 1;
        case 'h': case 'H': return 2;
        case 'i': case 'I': case 'f': return 4;
        case 'l': case 'L': return native ? (int)sizeof(long) : 4;
        case 'q': case 'Q': case 'd': return 8;
    }
    throw runtime_error(string("bad char in struct format: ") + code);
}

// يعطي (القيم المفككة أو البايتات المجمعة)
string structPack(const string& fmt, const vector<Value>* values, const string* data, vector<Value>* out, size_t* total) {
    size_t i = 0;
    bool big = false, native = true;
    if (!fmt.empty() && string("<>!=@").find(fmt[0]) != string::npos) {
        big = fmt[0] == '>' || fmt[0] == '!';
        native = fmt[0] == '@';
        i = 1;
    }
    string bytes;
    size_t at = 0, used = 0;
    while (i < fmt.size()) {
        if (isspace((unsigned char)fmt[i])) { i++; continue; }
        long long count = -1;
        while (i < fmt.size() && isdigit((unsigned char)fmt[i])) {
            count = max(0LL, count) * 10 + (fmt[i++] - '0');
            if (count > 100000) throw runtime_error("struct format is too long");
        }
        if (i >= fmt.size()) throw runtime_error("repeat count without a format");
        char code = fmt[i++];
        int size = sizeOf(code, native);
        if (native) while (at % size) { at++; bytes += '\0'; }
        long long repeat = count < 0 ? 1 : count;
        if (at + size * repeat > 100000) throw runtime_error("struct format is too long");
        for (long long k = 0; k < (code == 's' ? 1 : repeat); k++) {
            int width = code == 's' ? (int)repeat : size;
            if (data && at + width > data->size()) throw runtime_error("unpack needs more bytes");
            if (code == 'x') { bytes += '\0'; at++; continue; }
            if (values && used >= values->size()) throw runtime_error("pack needs more values");
            if (code == 's') {
                if (values) {
                    const Value& v = (*values)[used++];
                    string s = v.type == Value::LIST ? bytesOf(v) : v.show();
                    s.resize(width, '\0');
                    bytes += s;
                } else out->push_back(Value(data->substr(at, width)));
                at += width;
                continue;
            }
            unsigned long long raw = 0;
            if (values) {
                const Value& v = (*values)[used++];
                if (code == 'f') { float f = (float)v.asReal(); unsigned u; memcpy(&u, &f, 4); raw = u; }
                else if (code == 'd') { double d = v.asReal(); memcpy(&raw, &d, 8); }
                else if (code == '?') raw = v.truth() ? 1 : 0;
                else {
                    long long n = v.asNumber();
                    bool isSigned = islower((unsigned char)code);
                    long long lo = !isSigned ? 0 : size == 8 ? LLONG_MIN : -(1LL << (size * 8 - 1));
                    long long hi = size == 8 ? LLONG_MAX : isSigned ? (1LL << (size * 8 - 1)) - 1 : (1LL << (size * 8)) - 1;
                    if (n < lo || n > hi) throw runtime_error(string("number out of range for format ") + code);
                    raw = (unsigned long long)n;
                }
                for (int b = 0; b < size; b++) bytes += (char)(raw >> (8 * (big ? size - 1 - b : b)));
            } else {
                for (int b = 0; b < size; b++)
                    raw |= (unsigned long long)(unsigned char)(*data)[at + b] << (8 * (big ? size - 1 - b : b));
                if (code == 'f') { float f; unsigned u = (unsigned)raw; memcpy(&f, &u, 4); out->push_back(Value::Real(f)); }
                else if (code == 'd') { double d; memcpy(&d, &raw, 8); out->push_back(Value::Real(d)); }
                else if (code == '?') out->push_back(Value::Bool(raw != 0));
                else if (islower((unsigned char)code)) {
                    if (size < 8 && (raw >> (size * 8 - 1))) raw |= ~0ULL << (size * 8);
                    out->push_back(Value((long long)raw));
                } else {
                    if (raw > (unsigned long long)LLONG_MAX) throw runtime_error("number too large");
                    out->push_back(Value((long long)raw));
                }
            }
            at += size;
        }
    }
    if (values && used != values->size()) throw runtime_error("pack got too many values");
    if (total) *total = at;
    return bytes;
}

// ----- pickle: الأنواع الأساسية فقط، فلا ينفذ أي كود عند القراءة -----
void dump(string& o, const Value& v, int depth) {
    if (depth > 100) throw runtime_error("the data is too deep to pickle");
    auto le = [&](unsigned long long n, int bytes) { for (int k = 0; k < bytes; k++) o += (char)(n >> (8 * k)); };
    if (v.type == Value::NONE) o += 'N';
    else if (v.type == Value::BOOL) o += v.number ? '\x88' : '\x89';
    else if (v.type == Value::NUMBER) {
        if (v.number >= INT32_MIN && v.number <= INT32_MAX) { o += 'J'; le((unsigned long long)v.number, 4); }
        else { o += '\x8a'; o += '\x08'; le((unsigned long long)v.number, 8); }
    } else if (v.type == Value::REAL) {
        o += 'G';
        unsigned long long raw;
        memcpy(&raw, &v.real, 8);
        for (int k = 7; k >= 0; k--) o += (char)(raw >> (8 * k));
    } else if (v.type == Value::TEXT) { o += 'X'; le(v.text.size(), 4); o += v.text; }
    else if (v.type == Value::LIST) {
        o += v.frozen ? "(" : "](";
        for (const Value& x : *v.items) dump(o, x, depth + 1);
        o += v.frozen ? 't' : 'e';
    } else if (v.type == Value::DICT) {
        o += "}(";
        for (size_t k = 0; k < v.keys->size(); k++) { dump(o, (*v.keys)[k], depth + 1); dump(o, (*v.items)[k], depth + 1); }
        o += 'u';
    } else throw runtime_error("only numbers, texts, lists, tuples and dictionaries can be pickled");
    if (o.size() > 100000) throw runtime_error("the pickle is too large");
}

Value load(const string& s) {
    size_t at = 0;
    vector<Value> stack;
    vector<size_t> marks;
    map<unsigned long long, Value> memo;
    auto take = [&](size_t n) {
        if (n > s.size() - at) throw runtime_error("the pickle data is cut off");
        const char* p = s.data() + at;
        at += n;
        return p;
    };
    auto le = [&](int bytes) {
        const unsigned char* p = (const unsigned char*)take(bytes);
        unsigned long long n = 0;
        for (int k = bytes - 1; k >= 0; k--) n = (n << 8) | p[k];
        return n;
    };
    auto bad = []() { return runtime_error("this pickle is damaged or has types Pristern does not read"); };
    auto pop = [&]() {
        if (stack.empty() || (!marks.empty() && stack.size() <= marks.back())) throw bad();
        Value v = stack.back();
        stack.pop_back();
        return v;
    };
    auto fromMark = [&]() {
        if (marks.empty()) throw bad();
        vector<Value> v(stack.begin() + marks.back(), stack.end());
        stack.resize(marks.back());
        marks.pop_back();
        return v;
    };
    auto top = [&]() -> Value& { if (stack.empty()) throw bad(); return stack.back(); };
    auto setItem = [&](Value& dict, const Value& key, const Value& value) {
        if (dict.type != Value::DICT) throw bad();
        dict.keys->push_back(key);
        dict.items->push_back(value);
    };
    auto append = [&](Value& list, const Value& value) {
        if (list.type != Value::LIST || list.items->size() >= 100000) throw bad();
        list.items->push_back(value);
    };
    while (at < s.size()) {
        unsigned char op = (unsigned char)*take(1);
        if (stack.size() > 100000 || memo.size() > 100000) throw bad();
        switch (op) {
            case 0x80: take(1); break;
            case 0x95: take(8); break;
            case '.': if (stack.size() != 1 || !marks.empty()) throw bad(); return stack[0];
            case 'N': stack.push_back(Value()); break;
            case 0x88: stack.push_back(Value::Bool(true)); break;
            case 0x89: stack.push_back(Value::Bool(false)); break;
            case 'J': stack.push_back(Value((long long)(int32_t)le(4))); break;
            case 'K': stack.push_back(Value((long long)le(1))); break;
            case 'M': stack.push_back(Value((long long)le(2))); break;
            case 0x8a: {
                int n = (int)le(1);
                if (n > 8) throw runtime_error("number too large");
                unsigned long long raw = n ? le(n) : 0;
                if (n && n < 8 && (raw >> (n * 8 - 1))) raw |= ~0ULL << (n * 8);
                stack.push_back(Value((long long)raw));
                break;
            }
            case 'G': {
                const unsigned char* p = (const unsigned char*)take(8);
                unsigned long long raw = 0;
                for (int k = 0; k < 8; k++) raw = (raw << 8) | p[k];
                double d;
                memcpy(&d, &raw, 8);
                stack.push_back(Value::Real(d));
                break;
            }
            case 'X': case 0x8c: case 0x8d: {
                size_t n = (size_t)le(op == 'X' ? 4 : op == 0x8c ? 1 : 8);
                const char* p = take(n);
                stack.push_back(Value(string(p, n)));
                break;
            }
            case ']': stack.push_back(Value::List({})); break;
            case '}': stack.push_back(Value::Dict()); break;
            case ')': stack.push_back(tupleValue({})); break;
            case '(': marks.push_back(stack.size()); break;
            case 't': { auto v = fromMark(); stack.push_back(tupleValue(v)); break; }
            case 0x85: case 0x86: case 0x87: {
                vector<Value> v;
                for (int k = 0; k <= op - 0x85; k++) v.insert(v.begin(), pop());
                stack.push_back(tupleValue(v));
                break;
            }
            case 'a': { Value v = pop(); append(top(), v); break; }
            case 'e': { auto v = fromMark(); for (auto& x : v) append(top(), x); break; }
            case 's': { Value v = pop(), k = pop(); setItem(top(), k, v); break; }
            case 'u': {
                auto v = fromMark();
                if (v.size() % 2) throw bad();
                for (size_t k = 0; k < v.size(); k += 2) setItem(top(), v[k], v[k + 1]);
                break;
            }
            case 0x94: { unsigned long long n = memo.size(); memo[n] = top(); break; }
            case 'q': { unsigned long long n = le(1); memo[n] = top(); break; }
            case 'r': { unsigned long long n = le(4); memo[n] = top(); break; }
            case 'h': case 'j': {
                unsigned long long n = le(op == 'h' ? 1 : 4);
                if (!memo.count(n)) throw bad();
                stack.push_back(memo[n]);
                break;
            }
            default: throw bad();
        }
    }
    throw runtime_error("the pickle data is cut off");
}

// ----- decimal: أعداد عشرية دقيقة، التقريب ROUND_HALF_EVEN مثل Python -----
struct Dec { bool negative = false; string digits = "0"; long long exp = 0; };
const size_t decLimit = 20000;

string strip0(string s) { size_t k = s.find_first_not_of('0'); return k == string::npos ? "0" : s.substr(k); }
int cmpDigits(const string& a, const string& b) {
    if (a.size() != b.size()) return a.size() < b.size() ? -1 : 1;
    return a < b ? -1 : a > b ? 1 : 0;
}
string addDigits(const string& a, const string& b) {
    string r;
    int carry = 0;
    for (int i = (int)a.size() - 1, j = (int)b.size() - 1; i >= 0 || j >= 0 || carry; i--, j--) {
        int d = carry + (i >= 0 ? a[i] - '0' : 0) + (j >= 0 ? b[j] - '0' : 0);
        r += char('0' + d % 10);
        carry = d / 10;
    }
    reverse(r.begin(), r.end());
    return strip0(r);
}
string subDigits(const string& a, const string& b) {     // a >= b
    string r = a;
    int borrow = 0;
    for (int i = (int)a.size() - 1, j = (int)b.size() - 1; i >= 0; i--, j--) {
        int d = a[i] - '0' - borrow - (j >= 0 ? b[j] - '0' : 0);
        borrow = d < 0;
        r[i] = char('0' + (d + 10) % 10);
    }
    return strip0(r);
}
string mulDigits(const string& a, const string& b) {
    if (a.size() * b.size() > 4000000) throw runtime_error("the decimal number is too large");
    vector<int> r(a.size() + b.size(), 0);
    for (int i = (int)a.size() - 1; i >= 0; i--)
        for (int j = (int)b.size() - 1; j >= 0; j--) {
            int d = r[i + j + 1] + (a[i] - '0') * (b[j] - '0');
            r[i + j + 1] = d % 10;
            r[i + j] += d / 10;
        }
    string s;
    for (int d : r) s += char('0' + d);
    return strip0(s);
}
string divDigits(const string& a, const string& b, string& remainder) {
    if (a.size() * b.size() > 4000000) throw runtime_error("the decimal number is too large");
    string q;
    remainder = "0";
    for (char c : a) {
        remainder = strip0(remainder + c);
        int d = 0;
        while (cmpDigits(remainder, b) >= 0) { remainder = subDigits(remainder, b); d++; }
        q += char('0' + d);
    }
    return strip0(q);
}

Dec parseDec(const string& text) {
    string s;
    size_t a = text.find_first_not_of(" \t\r\n"), b = text.find_last_not_of(" \t\r\n");
    if (a != string::npos) s = text.substr(a, b - a + 1);
    auto bad = [&]() { return runtime_error("invalid decimal number: " + text); };
    Dec d;
    size_t i = 0;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) d.negative = s[i++] == '-';
    string digits;
    long long after = 0;
    bool dot = false;
    for (; i < s.size() && (isdigit((unsigned char)s[i]) || (s[i] == '.' && !dot)); i++) {
        if (s[i] == '.') { dot = true; continue; }
        digits += s[i];
        if (dot) after++;
    }
    if (digits.empty() || digits.size() > decLimit) throw bad();
    long long e = 0;
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
        i++;
        bool minus = false;
        if (i < s.size() && (s[i] == '+' || s[i] == '-')) minus = s[i++] == '-';
        if (i >= s.size()) throw bad();
        for (; i < s.size() && isdigit((unsigned char)s[i]); i++) if ((e = e * 10 + s[i] - '0') > 999999) throw bad();
        if (minus) e = -e;
    }
    if (i != s.size()) throw bad();
    d.digits = strip0(digits);
    d.exp = e - after;
    return d;
}

string decText(const Dec& d) {                             // مثل str(Decimal) في Python
    long long left = d.exp + (long long)d.digits.size();
    long long dot = d.exp <= 0 && left > -6 ? left : 1;
    string r;
    if (dot <= 0) r = "0." + string((size_t)-dot, '0') + d.digits;
    else if (dot >= (long long)d.digits.size()) r = d.digits + string((size_t)(dot - d.digits.size()), '0');
    else r = d.digits.substr(0, (size_t)dot) + "." + d.digits.substr((size_t)dot);
    if (left != dot) r += "E" + string(left - dot >= 0 ? "+" : "") + to_string(left - dot);
    return (d.negative ? "-" : "") + r;
}

// يحذف drop خانات من اليمين مع تقريب النصف إلى الزوجي
void dropDigits(Dec& d, long long drop) {
    if (drop <= 0) return;
    string kept = "0", rest;
    if (drop <= (long long)d.digits.size()) {
        kept = d.digits.substr(0, d.digits.size() - (size_t)drop);
        rest = d.digits.substr(d.digits.size() - (size_t)drop);
        if (kept.empty()) kept = "0";
    } else rest = "0" + d.digits;
    bool half = rest[0] == '5' && rest.find_first_not_of('0', 1) == string::npos;
    bool up = rest[0] > '5' || (rest[0] == '5' && !half) || (half && (kept.back() - '0') % 2);
    d.digits = up ? addDigits(kept, "1") : strip0(kept);
    d.exp += drop;
}

Dec rounded(Dec d, size_t precision) {
    if (d.digits.size() > precision) {
        dropDigits(d, (long long)(d.digits.size() - precision));
        if (d.digits.size() > precision) { d.digits.pop_back(); d.exp++; }
    }
    if (llabs(d.exp) > 999999) throw runtime_error("decimal number out of range");
    return d;
}

string padded(const Dec& d, long long exp) {               // المعامل عند أس أصغر
    if (d.digits == "0") return "0";
    if (d.exp - exp > (long long)decLimit) throw runtime_error("the decimal numbers differ too much in size");
    return d.digits + string((size_t)(d.exp - exp), '0');
}

Dec decAdd(const Dec& a, const Dec& b) {
    Dec r;
    r.exp = min(a.exp, b.exp);
    string x = padded(a, r.exp), y = padded(b, r.exp);
    if (a.negative == b.negative) { r.digits = addDigits(x, y); r.negative = a.negative; }
    else {
        int c = cmpDigits(x, y);
        r.digits = c >= 0 ? subDigits(x, y) : subDigits(y, x);
        r.negative = c > 0 ? a.negative : c < 0 ? b.negative : false;
    }
    return r;
}

Value decimalCall(const string& op, const string& first, const string& second, long long precision) {
    if (precision < 1 || precision > 5000) throw runtime_error("precision must be from 1 to 5000");
    size_t p = (size_t)precision;
    Dec a = parseDec(first);
    if (op == "parse") return Value(decText(a));
    if (op == "neg" || op == "abs") {
        a.negative = op == "neg" ? !a.negative && a.digits != "0" : false;
        return Value(decText(rounded(a, p)));
    }
    Dec b = parseDec(second);
    if (op == "add") return Value(decText(rounded(decAdd(a, b), p)));
    if (op == "sub" || op == "cmp") {
        Dec minus = b;
        minus.negative = !b.negative;
        Dec r = decAdd(a, minus);
        if (op == "cmp") return Value((long long)(r.digits == "0" ? 0 : r.negative ? -1 : 1));
        return Value(decText(rounded(r, p)));
    }
    if (op == "mul") {
        Dec r;
        r.negative = a.negative != b.negative;
        r.digits = mulDigits(a.digits, b.digits);
        r.exp = a.exp + b.exp;
        return Value(decText(rounded(r, p)));
    }
    if (op == "quantize") {
        Dec r = a;
        if (b.exp > r.exp) dropDigits(r, b.exp - r.exp);
        else { r.digits = padded(r, b.exp); r.exp = b.exp; }
        r.exp = b.exp;
        if (r.digits.size() > p) throw runtime_error("quantize result has too many digits");
        return Value(decText(r));
    }
    if (b.digits == "0") throw runtime_error("division by zero");
    Dec r;
    r.negative = a.negative != b.negative;
    long long ideal = a.exp - b.exp;
    string rest;
    if (op == "div") {
        if (a.digits == "0") { r.exp = ideal; return Value(decText(r)); }
        long long shift = (long long)b.digits.size() - (long long)a.digits.size() + precision + 1;
        r.exp = ideal - shift;
        r.digits = shift >= 0 ? divDigits(a.digits + string((size_t)shift, '0'), b.digits, rest)
                              : divDigits(a.digits, b.digits + string((size_t)-shift, '0'), rest);
        if (rest != "0") { if ((r.digits.back() - '0') % 5 == 0) r.digits = addDigits(r.digits, "1"); }
        else while (r.exp < ideal && r.digits.size() > 1 && r.digits.back() == '0') { r.digits.pop_back(); r.exp++; }
        return Value(decText(rounded(r, p)));
    }
    long long low = min(a.exp, b.exp);                     // floordiv و mod
    string x = padded(a, low), y = padded(b, low), q = divDigits(x, y, rest);
    if (q.size() > p) throw runtime_error("integer division result has too many digits");
    if (op == "floordiv") { r.digits = q; return Value(decText(r)); }
    r.negative = a.negative;
    r.digits = rest;
    r.exp = low;
    return Value(decText(rounded(r, p)));
}

// ----- xml -----
struct Xml {
    const string& s;
    size_t at = 0;
    int count = 0;
    runtime_error bad(const string& why) {
        return runtime_error("XML error on line " + to_string(1 + std::count(s.begin(), s.begin() + min(at, s.size()), '\n')) + ": " + why);
    }
    bool is(const char* word) const { return s.compare(at, strlen(word), word) == 0; }
    void skipPast(const char* end) {
        size_t k = s.find(end, at);
        if (k == string::npos) throw bad("not closed");
        at = k + strlen(end);
    }
    void space() { while (at < s.size() && isspace((unsigned char)s[at])) at++; }
    void misc() {                                           // تعليقات ومقدمة وتعريف النوع
        while (true) {
            space();
            if (is("<!--")) skipPast("-->");
            else if (is("<?")) skipPast("?>");
            else if (is("<!DOCTYPE")) {
                int depth = 0;
                for (; at < s.size(); at++) {
                    if (s[at] == '[') depth++;
                    else if (s[at] == ']') depth--;
                    else if (s[at] == '>' && depth <= 0) break;
                }
                at++;
            } else return;
        }
    }
    string name() {
        size_t start = at;
        while (at < s.size() && !isspace((unsigned char)s[at]) && !strchr("<>/=\"'", s[at])) at++;
        if (at == start) throw bad("a name is missing");
        return s.substr(start, at - start);
    }
    void entity(string& out) {
        size_t end = s.find(';', at);
        if (end == string::npos || end - at > 12) throw bad("bad & (write &amp;)");
        string e = s.substr(at + 1, end - at - 1);
        at = end + 1;
        if (e == "amp") out += '&';
        else if (e == "lt") out += '<';
        else if (e == "gt") out += '>';
        else if (e == "quot") out += '"';
        else if (e == "apos") out += '\'';
        else if (e.size() > 1 && e[0] == '#') {
            bool hex = e[1] == 'x';
            char* stop = nullptr;
            long code = strtol(e.c_str() + (hex ? 2 : 1), &stop, hex ? 16 : 10);
            if (!stop || *stop || code <= 0 || code > 0x10FFFF) throw bad("unknown character");
            if (code < 0x80) out += (char)code;
            else if (code < 0x800) { out += (char)(0xC0 | code >> 6); out += (char)(0x80 | (code & 63)); }
            else if (code < 0x10000) { out += (char)(0xE0 | code >> 12); out += (char)(0x80 | ((code >> 6) & 63)); out += (char)(0x80 | (code & 63)); }
            else { out += (char)(0xF0 | code >> 18); out += (char)(0x80 | ((code >> 12) & 63)); out += (char)(0x80 | ((code >> 6) & 63)); out += (char)(0x80 | (code & 63)); }
        } else throw bad("unknown entity &" + e + ";");
    }
    string textUntil(char stop) {
        string out;
        while (at < s.size() && s[at] != stop) {
            if (s[at] == '&') entity(out);
            else if (s[at] == '\r') { out += '\n'; at += at + 1 < s.size() && s[at + 1] == '\n' ? 2 : 1; }
            else out += s[at++];
        }
        return out;
    }
    Value element(int depth) {                             // [الوسم، الصفات، النص، الذيل، الأبناء]
        if (depth > 200 || ++count > 20000) throw bad("the document is too large");
        if (at >= s.size() || s[at] != '<') throw bad("an element is expected");
        at++;
        string tag = name();
        Value attributes = Value::Dict();
        vector<Value> children;
        string text;
        while (true) {
            space();
            if (is("/>")) { at += 2; break; }
            if (is(">")) {
                at++;
                while (true) {
                    string piece = textUntil('<');
                    if (children.empty()) text += piece;
                    else (*children.back().items)[3].text += piece;
                    if (at >= s.size()) throw bad("<" + tag + "> is not closed");
                    if (is("<!--")) skipPast("-->");
                    else if (is("<?")) skipPast("?>");
                    else if (is("<![CDATA[")) {
                        size_t start = at + 9;
                        skipPast("]]>");
                        string raw = s.substr(start, at - 3 - start);
                        if (children.empty()) text += raw;
                        else (*children.back().items)[3].text += raw;
                    } else if (is("</")) {
                        at += 2;
                        if (name() != tag) throw bad("wrong closing tag for <" + tag + ">");
                        space();
                        if (!is(">")) throw bad("> is expected");
                        at++;
                        break;
                    } else children.push_back(element(depth + 1));
                }
                break;
            }
            string key = name();
            space();
            if (!is("=")) throw bad("= is expected after " + key);
            at++;
            space();
            if (at >= s.size() || (s[at] != '"' && s[at] != '\'')) throw bad("a quoted value is expected");
            char quote = s[at++];
            string value = textUntil(quote);
            if (at >= s.size()) throw bad("a quote is not closed");
            at++;
            for (const Value& k : *attributes.keys) if (k.text == key) throw bad("repeated attribute " + key);
            attributes.keys->push_back(Value(key));
            attributes.items->push_back(Value(value));
        }
        return Value::List({Value(tag), attributes, Value(text), Value(string()), Value::List(children)});
    }
};
Value parseXml(const string& text) {
    Xml x{text};
    if (x.is("\xEF\xBB\xBF")) x.at = 3;
    x.misc();
    Value root = x.element(0);
    x.misc();
    if (x.at < text.size()) throw x.bad("text after the root element");
    return root;
}

// ----- subprocess -----
Value runProgram(const Value& command, bool shell, bool capture, const string& input, bool hasInput) {
    vector<string> args;
    if (command.type == Value::LIST) for (const Value& v : *command.items) args.push_back(v.show());
    else args.push_back(command.show());
    if (args.empty() || args[0].empty()) throw runtime_error("no program to run");
    namespace fs = std::filesystem;
    static int serial = 0;
    fs::path base = fs::temp_directory_path() /
        ("pristern_run_" + to_string((long long)chrono::steady_clock::now().time_since_epoch().count()) + "_" + to_string(++serial));
    fs::path files[3] = {base.string() + ".in", base.string() + ".out", base.string() + ".err"};
    struct Cleanup { fs::path* f; ~Cleanup() { error_code e; for (int k = 0; k < 3; k++) fs::remove(f[k], e); } } cleanup{files};
    FILE* streams[3] = {nullptr, nullptr, nullptr};
    int saved[3] = {-1, -1, -1};
    cout << flush;
    fflush(stdout);
    if (hasInput) { ofstream(files[0], ios::binary) << input; streams[0] = fopen(files[0].string().c_str(), "rb"); }
    if (capture) {
        streams[1] = fopen(files[1].string().c_str(), "wb");
        streams[2] = fopen(files[2].string().c_str(), "wb");
    }
    for (int k = 0; k < 3; k++)
        if (streams[k]) { saved[k] = dup(k); dup2(fileno(streams[k]), k); }
    long long status = -1;
    bool started = true;
#ifdef _WIN32
    if (shell) {
        status = system(args[0].c_str());
    } else {
        // قواعد ويندوز في فصل المعاملات
        vector<wstring> quoted;
        for (const string& a : args) {
            wstring w = fs::u8path(a).wstring(), q = L"\"";
            if (!w.empty() && w.find_first_of(L" \t\"") == wstring::npos) {   // مثل Python: نقتبس عند الحاجة فقط
                quoted.push_back(w);
                continue;
            }
            size_t slashes = 0;
            for (wchar_t c : w) {
                if (c == L'\\') { slashes++; continue; }
                if (c == L'"') q.append(slashes * 2 + 1, L'\\');
                else q.append(slashes, L'\\');
                slashes = 0;
                q += c;
            }
            q.append(slashes * 2, L'\\');
            quoted.push_back(q + L"\"");
        }
        vector<const wchar_t*> argvw;
        for (const wstring& q : quoted) argvw.push_back(q.c_str());
        argvw.push_back(nullptr);
        status = _wspawnvp(_P_WAIT, fs::u8path(args[0]).wstring().c_str(), argvw.data());
        started = status != -1;
    }
#else
    pid_t child = fork();
    if (child == 0) {
        vector<char*> argv;
        if (shell) argv = {(char*)"sh", (char*)"-c", (char*)args[0].c_str()};
        else for (string& a : args) argv.push_back((char*)a.c_str());
        argv.push_back(nullptr);
        execvp(argv[0], argv.data());
        _exit(127);
    }
    if (child > 0) {
        int wait = 0;
        waitpid(child, &wait, 0);
        status = WIFEXITED(wait) ? WEXITSTATUS(wait) : -WTERMSIG(wait);
        started = shell || status != 127;
    } else started = false;
#endif
    for (int k = 0; k < 3; k++) {
        if (saved[k] >= 0) { dup2(saved[k], k); close(saved[k]); }
        if (streams[k]) fclose(streams[k]);
    }
    if (!started) throw runtime_error("cannot run the program " + args[0]);
    auto text = [&](const fs::path& f) {
        if (!capture) return string();
        ifstream file(f, ios::binary);
        string out, chunk(65536, '\0');
        while (file.read(&chunk[0], chunk.size()) || file.gcount()) {
            out.append(chunk, 0, (size_t)file.gcount());
            if (out.size() > 10000000) throw runtime_error("the program printed too much");
        }
        string clean;                                      // نهايات أسطر ويندوز مثل text=True
        for (size_t k = 0; k < out.size(); k++)
            if (!(out[k] == '\r' && k + 1 < out.size() && out[k + 1] == '\n')) clean += out[k];
        return clean;
    };
    return Value::List({Value(status), Value(text(files[1])), Value(text(files[2]))});
}
}  // namespace formats

Value formatsCall(const string& name, const vector<Value>& a) {
    using namespace formats;
    if (name == "_struct_pack") {
        if (a[1].type != Value::LIST) throw runtime_error("pack needs values");
        return byteList(structPack(a[0].show(), a[1].items.get(), nullptr, nullptr, nullptr));
    }
    if (name == "_struct_unpack") {
        string data = bytesOf(a[1]);
        vector<Value> out;
        size_t total = 0;
        structPack(a[0].show(), nullptr, &data, &out, &total);
        if (total != data.size()) throw runtime_error("unpack needs exactly " + to_string(total) + " bytes");
        return tupleValue(out);
    }
    if (name == "_struct_size") {
        string zeros(100008, '\0');
        vector<Value> out;
        size_t total = 0;
        structPack(a[0].show(), nullptr, &zeros, &out, &total);
        return Value((long long)total);
    }
    if (name == "_pickle_dumps") { string o = "\x80\x02"; dump(o, a[0], 0); o += '.'; return byteList(o); }
    if (name == "_pickle_loads") return load(bytesOf(a[0]));
    if (name == "_bytes_read") {
        ifstream file(filesystem::u8path(a[0].show()), ios::binary);
        if (!file) throw runtime_error("cannot open file " + a[0].show());
        string s;
        char c;
        while (s.size() <= 100000 && file.get(c)) s += c;
        return byteList(s);
    }
    if (name == "_bytes_write") {
        string data = bytesOf(a[1]);
        ofstream file(filesystem::u8path(a[0].show()), ios::binary);
        file.write(data.data(), data.size());
        file.flush();
        if (!file) throw runtime_error("cannot write file " + a[0].show());
        return Value((long long)data.size());
    }
    if (name == "_decimal") return decimalCall(a[0].show(), a[1].show(), a[2].show(), a[3].asNumber());
    if (name == "_xml_parse") return parseXml(a[0].show());
    if (name == "_proc_run")
        return runProgram(a[0], a[1].truth(), a[2].truth(), a[3].show(), a[4].truth());
    throw runtime_error("unknown function " + name);
}
