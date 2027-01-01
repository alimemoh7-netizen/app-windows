// جزء من مفسر Pristern، يُضمّن من pristern.cpp
// ---------- أساس مكتبة pygame: أسطح رسم ونافذة وأحداث وصوت ----------
// دوال ويندوز تحمل وقت التشغيل من user32 و gdi32 و winmm، فلا حاجة إلى windows.h

namespace pg {

map<long long, Image> surfaces;
long long surfaceCount = 0;

// رموز المفاتيح مثل pygame 2
const long long K_ARROW = 1073741904LL;   // يمين +0..: يمين 03، يسار 04، أسفل 05، فوق 06

struct Event { int type; long long key; int x, y, button; string unicode; };
const int QUIT = 256, KEYDOWN = 768, KEYUP = 769, MOUSEMOTION = 1024, MOUSEBUTTONDOWN = 1025, MOUSEBUTTONUP = 1026;
vector<Event> queue;
map<long long, bool> down;
int mouseX = 0, mouseY = 0;
bool buttons[3] = {false, false, false};

void push(const Event& e) { if (queue.size() < 1000) queue.push_back(e); }

Image& find(const Value& v) {
    auto it = surfaces.find(v.asNumber());
    if (it == surfaces.end()) throw runtime_error("the surface does not exist (was pygame.quit() called?)");
    return it->second;
}

long long keep(Image image) {
    if (surfaces.size() >= 2000) throw runtime_error("too many surfaces: load images once, before the game loop");
    surfaces[++surfaceCount] = move(image);
    return surfaceCount;
}

Image make(long long w, long long h, const vector<double>& rgb, bool clear) {
    checkSize(w, h);
    Image image{(int)w, (int)h, vector<unsigned char>((size_t)(w * h) * 3)};
    for (size_t k = 0; k < image.p.size(); k += 3)
        for (int c = 0; c < 3; c++) image.p[k + c] = (unsigned char)rgb[2 - c];
    if (clear) image.a.assign((size_t)(w * h), 0);
    return image;
}

vector<double> color(const Value& v) {
    vector<double> c = numberList(v);
    if (c.size() < 3) throw runtime_error("a color needs 3 numbers");
    c.resize(3);
    for (double& d : c) d = max(0.0, min(255.0, d));
    return c;
}

void put(Image& image, long long x, long long y, const vector<double>& rgb, int alpha = 255) {
    if (x < 0 || y < 0 || x >= image.w || y >= image.h || alpha <= 0) return;
    size_t at = (size_t)y * image.w + x;
    for (int c = 0; c < 3; c++) {
        unsigned char& d = image.p[at * 3 + c];
        d = (unsigned char)(((int)rgb[2 - c] * alpha + d * (255 - alpha) + 127) / 255);
    }
    if (!image.a.empty()) image.a[at] = (unsigned char)(alpha + image.a[at] * (255 - alpha) / 255);
}

void fillRect(Image& image, long long x, long long y, long long w, long long h, const vector<double>& rgb) {
    long long x1 = min((long long)image.w, x + w), y1 = min((long long)image.h, y + h);
    x = max(0LL, x);
    y = max(0LL, y);
    for (long long j = y; j < y1; j++)
        for (long long i = x; i < x1; i++) {
            size_t at = (size_t)j * image.w + i;
            for (int c = 0; c < 3; c++) image.p[at * 3 + c] = (unsigned char)rgb[2 - c];
            if (!image.a.empty()) image.a[at] = 255;
        }
}

// الرسم على سطح شفاف يجعل النقاط المرسومة ظاهرة
void draw(Image& image, const string& shape, const vector<double>& p, const vector<double>& rgb, int width) {
    if (shape == "rect") {
        if (p.size() != 4) throw runtime_error("a rect needs x, y, width, height");
        long long x = llround(p[0]), y = llround(p[1]), w = llround(p[2]), h = llround(p[3]);
        if (w <= 0 || h <= 0) return;
        if (width <= 0 || width * 2 >= min(w, h)) { fillRect(image, x, y, w, h, rgb); return; }
        fillRect(image, x, y, w, width, rgb);
        fillRect(image, x, y + h - width, w, width, rgb);
        fillRect(image, x, y, width, h, rgb);
        fillRect(image, x + w - width, y, width, h, rgb);
        return;
    }
    Image layer{image.w, image.h, vector<unsigned char>()};
    vector<double> box = p;
    string kind = shape;
    if (shape == "circle" || shape == "ellipse") {
        double rx, ry, cx, cy;
        if (shape == "circle") {
            if (p.size() != 3) throw runtime_error("a circle needs a center and a radius");
            cx = p[0]; cy = p[1]; rx = ry = p[2];
        } else {
            if (p.size() != 4) throw runtime_error("an ellipse needs a rect");
            rx = p[2] / 2; ry = p[3] / 2; cx = p[0] + rx; cy = p[1] + ry;
        }
        if (rx < 0.5 || ry < 0.5) return;
        bool ring = width > 0 && width < min(rx, ry);
        double a = rx - width, b = ry - width;
        for (long long y = max(0LL, (long long)floor(cy - ry)); y <= min((long long)image.h - 1, (long long)ceil(cy + ry)); y++)
            for (long long x = max(0LL, (long long)floor(cx - rx)); x <= min((long long)image.w - 1, (long long)ceil(cx + rx)); x++) {
                double dx = x + 0.5 - cx, dy = y + 0.5 - cy;
                if (dx * dx / (rx * rx) + dy * dy / (ry * ry) > 1) continue;
                if (ring && dx * dx / (a * a) + dy * dy / (b * b) <= 1) continue;
                put(image, x, y, rgb);
            }
        return;
    }
    if (shape == "line" || shape == "lines" || (shape == "polygon" && width > 0)) {
        size_t n = p.size() / 2;
        if (n < 2) throw runtime_error("a line needs 2 points");
        int thick = max(1, min(width, 1000));
        size_t last = shape == "polygon" ? n : n - 1;
        for (size_t k = 0; k < last; k++) {
            size_t j = (k + 1) % n;
            double x0 = p[k * 2], y0 = p[k * 2 + 1], x1 = p[j * 2], y1 = p[j * 2 + 1];
            int steps = (int)min(20000.0, ceil(max(fabs(x1 - x0), fabs(y1 - y0))));
            bool flat = fabs(x1 - x0) >= fabs(y1 - y0);
            for (int s = 0; s <= steps; s++) {
                double t = steps ? (double)s / steps : 0;
                long long x = llround(x0 + (x1 - x0) * t), y = llround(y0 + (y1 - y0) * t);
                for (int w = -(thick - 1) / 2; w <= thick / 2; w++) put(image, x + (flat ? 0 : w), y + (flat ? w : 0), rgb);
            }
        }
        return;
    }
    if (shape == "polygon") {
        size_t n = p.size() / 2;
        if (n < 3) throw runtime_error("a polygon needs 3 points");
        for (int y = 0; y < image.h; y++) {
            vector<double> xs;
            for (size_t k = 0; k < n; k++) {
                size_t j = (k + 1) % n;
                double y0 = p[k * 2 + 1], y1 = p[j * 2 + 1];
                if ((y0 <= y && y1 > y) || (y1 <= y && y0 > y))
                    xs.push_back(p[k * 2] + (y - y0) / (y1 - y0) * (p[j * 2] - p[k * 2]));
            }
            sort(xs.begin(), xs.end());
            for (size_t k = 0; k + 1 < xs.size(); k += 2)
                for (long long x = max(0LL, (long long)ceil(xs[k])); x <= (long long)floor(xs[k + 1]) && x < image.w; x++)
                    put(image, x, y, rgb);
        }
        draw(image, "polygon", p, rgb, 1);
        return;
    }
    throw runtime_error("unknown shape " + shape);
}

void blit(Image& target, const Image& from, long long x, long long y, long long sx, long long sy, long long sw, long long sh,
          const vector<double>& key, int alpha) {
    Image copyOf;
    const Image* in = &from;
    if (&from == &target) { copyOf = from; in = &copyOf; }
    long long x1 = min(sx + sw, (long long)in->w), y1 = min(sy + sh, (long long)in->h);
    for (long long j = max(0LL, sy); j < y1; j++) {
        long long ty = y + (j - sy);
        if (ty < 0 || ty >= target.h) continue;
        for (long long i = max(0LL, sx); i < x1; i++) {
            long long tx = x + (i - sx);
            if (tx < 0 || tx >= target.w) continue;
            size_t s = (size_t)j * in->w + i;
            const unsigned char* c = &in->p[s * 3];
            if (!key.empty() && c[2] == (int)key[0] && c[1] == (int)key[1] && c[0] == (int)key[2]) continue;
            int a = in->a.empty() ? alpha : in->a[s] * alpha / 255;
            if (a == 255) {
                size_t t = (size_t)ty * target.w + tx;
                memcpy(&target.p[t * 3], c, 3);
                if (!target.a.empty()) target.a[t] = 255;
            } else put(target, tx, ty, {(double)c[2], (double)c[1], (double)c[0]}, a);
        }
    }
}

// تحويلات الصورة مع شفافيتها
Image change(const Image& in, const string& op, double a, double b) {
    auto apply = [&](const Image& src) {
        if (op == "scale") return resized(src, llround(a), llround(b), false);
        if (op == "smooth") return resized(src, llround(a), llround(b), true);
        if (op == "rotate") return turned(src, a, true);
        Image out = src;                                   // flip
        for (int y = 0; y < src.h; y++)
            for (int x = 0; x < src.w; x++) {
                int sx = a != 0 ? src.w - 1 - x : x, sy = b != 0 ? src.h - 1 - y : y;
                memcpy(&out.p[((size_t)y * src.w + x) * 3], &src.p[((size_t)sy * src.w + sx) * 3], 3);
            }
        return out;
    };
    Image plain{in.w, in.h, in.p};
    Image out = apply(plain);
    out.a.clear();
    if (!in.a.empty() || (op == "rotate" && fmod(a, 90) != 0)) {   // أركان التدوير شفافة
        Image mask{in.w, in.h, vector<unsigned char>(in.p.size(), 255)};
        if (!in.a.empty())
            for (size_t k = 0; k < in.a.size(); k++) mask.p[k * 3] = mask.p[k * 3 + 1] = mask.p[k * 3 + 2] = in.a[k];
        Image turnedMask = apply(mask);
        out.a.resize((size_t)out.w * out.h);
        for (size_t k = 0; k < out.a.size(); k++) out.a[k] = turnedMask.p[k * 3];
    }
    return out;
}

#ifdef _WIN32
// ----- نافذة ويندوز -----
typedef void* Handle;
typedef long long(__stdcall* WindowProc)(Handle, unsigned, unsigned long long, long long);
struct WindowClass {
    unsigned size, style;
    WindowProc proc;
    int classExtra, windowExtra;
    Handle instance, icon, cursor, background;
    const wchar_t* menu;
    const wchar_t* name;
    Handle smallIcon;
};
struct Message { Handle window; unsigned message; unsigned long long wparam; long long lparam; unsigned time; int x, y; unsigned extra; };
struct Box { int left, top, right, bottom; };
struct BitmapHeader { unsigned size; int width, height; unsigned short planes, bits; unsigned compression, imageSize; int xPels, yPels; unsigned used, important; unsigned colors[3]; };

template <class F> void need(F& f, const char* library, const char* name) {
    if (f) return;
    void* module = pristernLoadLibrary(library);
    f = module ? reinterpret_cast<F>(pristernFindSymbol(module, name)) : nullptr;
    if (!f) throw runtime_error(string("this Windows is missing ") + name);
}
#define PG_API(lib, result, name, args) \
    result(__stdcall* name##_ptr) args = nullptr; \
    template <class... A> result name(A... a) { need(name##_ptr, lib, #name); return name##_ptr(a...); }
PG_API("user32.dll", unsigned short, RegisterClassExW, (const WindowClass*))
PG_API("user32.dll", Handle, CreateWindowExW, (unsigned, const wchar_t*, const wchar_t*, unsigned, int, int, int, int, Handle, Handle, Handle, void*))
PG_API("user32.dll", long long, DefWindowProcW, (Handle, unsigned, unsigned long long, long long))
PG_API("user32.dll", int, DestroyWindow, (Handle))
PG_API("user32.dll", int, PeekMessageW, (Message*, Handle, unsigned, unsigned, unsigned))
PG_API("user32.dll", int, TranslateMessage, (const Message*))
PG_API("user32.dll", long long, DispatchMessageW, (const Message*))
PG_API("user32.dll", int, PostMessageW, (Handle, unsigned, unsigned long long, long long))
PG_API("user32.dll", int, ShowWindow, (Handle, int))
PG_API("user32.dll", int, SetForegroundWindow, (Handle))
PG_API("user32.dll", int, AdjustWindowRect, (Box*, unsigned, int))
PG_API("user32.dll", int, SetWindowTextW, (Handle, const wchar_t*))
PG_API("user32.dll", Handle, GetDC, (Handle))
PG_API("user32.dll", int, ReleaseDC, (Handle, Handle))
PG_API("user32.dll", Handle, BeginPaint, (Handle, void*))
PG_API("user32.dll", int, EndPaint, (Handle, const void*))
PG_API("user32.dll", Handle, LoadCursorW, (Handle, const wchar_t*))
PG_API("user32.dll", Handle, SetCapture, (Handle))
PG_API("user32.dll", int, ReleaseCapture, ())
PG_API("gdi32.dll", int, StretchDIBits, (Handle, int, int, int, int, int, int, int, int, const void*, const BitmapHeader*, unsigned, unsigned long))
PG_API("gdi32.dll", Handle, CreateCompatibleDC, (Handle))
PG_API("gdi32.dll", Handle, CreateDIBSection, (Handle, const BitmapHeader*, unsigned, void**, Handle, unsigned long))
PG_API("gdi32.dll", Handle, SelectObject, (Handle, Handle))
PG_API("gdi32.dll", int, DeleteObject, (Handle))
PG_API("gdi32.dll", int, DeleteDC, (Handle))
PG_API("gdi32.dll", Handle, CreateFontW, (int, int, int, int, int, unsigned long, unsigned long, unsigned long, unsigned long, unsigned long, unsigned long, unsigned long, unsigned long, const wchar_t*))
PG_API("gdi32.dll", unsigned long, SetTextColor, (Handle, unsigned long))
PG_API("gdi32.dll", int, SetBkMode, (Handle, int))
PG_API("gdi32.dll", int, TextOutW, (Handle, int, int, const wchar_t*, int))
PG_API("gdi32.dll", int, GetTextExtentPoint32W, (Handle, const wchar_t*, int, int*))
PG_API("winmm.dll", int, PlaySoundW, (const wchar_t*, Handle, unsigned long))
#undef PG_API

Handle window = nullptr;
Image shown;                                       // آخر صورة عرضت، لإعادة الرسم
wchar_t highSurrogate = 0;

BitmapHeader header(int w, int h) {
    BitmapHeader b{};
    b.size = 40;
    b.width = w;
    b.height = -h;                                 // من أعلى إلى أسفل
    b.planes = 1;
    b.bits = 32;
    return b;
}

void paint(Handle dc) {
    if (shown.w < 1) return;
    vector<unsigned> pixels((size_t)shown.w * shown.h);
    for (size_t k = 0; k < pixels.size(); k++)
        pixels[k] = shown.p[k * 3] | shown.p[k * 3 + 1] << 8 | shown.p[k * 3 + 2] << 16;
    BitmapHeader b = header(shown.w, shown.h);
    StretchDIBits(dc, 0, 0, shown.w, shown.h, 0, 0, shown.w, shown.h, (const void*)pixels.data(), (const BitmapHeader*)&b, 0u, 0x00CC0020ul);
}

long long virtualKey(unsigned long long vk) {      // مفتاح ويندوز إلى رمز pygame
    if (vk >= 'A' && vk <= 'Z') return (long long)vk + 32;
    if (vk >= '0' && vk <= '9') return (long long)vk;
    if (vk >= 0x60 && vk <= 0x69) return '0' + (long long)(vk - 0x60);
    if (vk >= 0x70 && vk <= 0x7B) return 1073741882LL + (long long)(vk - 0x70);   // F1..F12
    switch (vk) {
        case 0x08: return 8;   case 0x09: return 9;   case 0x0D: return 13;  case 0x1B: return 27;  case 0x20: return 32;
        case 0x2E: return 127;
        case 0x25: return 1073741904LL; case 0x26: return 1073741906LL; case 0x27: return 1073741903LL; case 0x28: return 1073741905LL;
        case 0x10: return 1073742049LL; case 0x11: return 1073742048LL; case 0x12: return 1073742050LL;
        case 0xBA: return ';'; case 0xBB: return '='; case 0xBC: return ','; case 0xBD: return '-'; case 0xBE: return '.';
        case 0xBF: return '/'; case 0xC0: return '`'; case 0xDB: return '['; case 0xDC: return '\\'; case 0xDD: return ']'; case 0xDE: return '\'';
    }
    return 0;
}

long long __stdcall windowProc(Handle w, unsigned message, unsigned long long wp, long long lp) {
    int x = (short)(lp & 0xFFFF), y = (short)((lp >> 16) & 0xFFFF);
    switch (message) {
        case 0x0010: push({QUIT, 0, 0, 0, 0, ""}); return 0;                 // WM_CLOSE
        case 0x000F: {                                                      // WM_PAINT
            unsigned long long ps[16];
            Handle dc = BeginPaint(w, (void*)ps);
            paint(dc);
            EndPaint(w, (const void*)ps);
            return 0;
        }
        case 0x0100: case 0x0104: {                                         // مفتاح ضغط
            long long key = virtualKey(wp);
            down[key] = true;
            if (!(lp & (1LL << 30))) push({KEYDOWN, key, 0, 0, 0, ""});
            if (message == 0x0104) break;
            return 0;
        }
        case 0x0101: case 0x0105: {
            long long key = virtualKey(wp);
            down[key] = false;
            push({KEYUP, key, 0, 0, 0, ""});
            if (message == 0x0105) break;
            return 0;
        }
        case 0x0102: {                                                      // WM_CHAR
            wchar_t c = (wchar_t)wp;
            if (c >= 0xD800 && c < 0xDC00) { highSurrogate = c; return 0; }
            wstring text;
            if (c >= 0xDC00 && c < 0xE000 && highSurrogate) text += highSurrogate;
            highSurrogate = 0;
            text += c;
            for (size_t k = queue.size(); k-- > 0;)
                if (queue[k].type == KEYDOWN) {
                    if (queue[k].unicode.empty()) queue[k].unicode = filesystem::path(text).u8string();
                    break;
                }
            return 0;
        }
        case 0x0200:                                                        // حركة الفأرة
            mouseX = x; mouseY = y;
            push({MOUSEMOTION, 0, x, y, 0, ""});
            return 0;
        case 0x0201: case 0x0204: case 0x0207: case 0x0202: case 0x0205: case 0x0208: {
            bool press = message == 0x0201 || message == 0x0204 || message == 0x0207;
            int button = message <= 0x0202 ? 1 : message <= 0x0205 ? 3 : 2;
            buttons[button - 1] = press;
            if (press) SetCapture(w); else ReleaseCapture();
            mouseX = x; mouseY = y;
            push({press ? MOUSEBUTTONDOWN : MOUSEBUTTONUP, 0, x, y, button, ""});
            return 0;
        }
        case 0x020A: {                                                      // العجلة: 4 و 5
            int button = (short)(wp >> 16) > 0 ? 4 : 5;
            push({MOUSEBUTTONDOWN, 0, mouseX, mouseY, button, ""});
            push({MOUSEBUTTONUP, 0, mouseX, mouseY, button, ""});
            return 0;
        }
        case 0x0008: down.clear(); return 0;                                // فقدت النافذة التركيز
    }
    return DefWindowProcW(w, message, wp, lp);
}

void pump() {
    if (!window) return;
    Message m;
    for (int k = 0; k < 500 && PeekMessageW(&m, (Handle)nullptr, 0u, 0u, 1u); k++) {
        TranslateMessage((const Message*)&m);
        DispatchMessageW((const Message*)&m);
    }
}

wstring wide(const string& s) { return filesystem::u8path(s).wstring(); }

void openWindow(int w, int h, const string& title) {
    static bool registered = false;
    if (!registered) {
        WindowClass c{};
        c.size = sizeof c;
        c.proc = windowProc;
        c.cursor = LoadCursorW((Handle)nullptr, (const wchar_t*)32512);
        c.name = L"PristernGame";
        if (!RegisterClassExW((const WindowClass*)&c)) throw runtime_error("cannot create the game window");
        registered = true;
    }
    if (window) DestroyWindow(window);
    const unsigned style = 0x00CA0000;             // عنوان وزر إغلاق وتصغير
    Box box{0, 0, w, h};
    AdjustWindowRect(&box, style, 0);
    wstring text = wide(title);
    window = CreateWindowExW(0u, (const wchar_t*)L"PristernGame", text.c_str(), style, (int)0x80000000, (int)0x80000000,
                             box.right - box.left, box.bottom - box.top, (Handle)nullptr, (Handle)nullptr, (Handle)nullptr, (void*)nullptr);
    if (!window) throw runtime_error("cannot create the game window");
    ShowWindow(window, 5);
    SetForegroundWindow(window);
    pump();
}
void closeWindow() { if (window) { pump(); DestroyWindow(window); window = nullptr; shown = Image(); } }
void present(const Image& image) {
    if (!window) return;
    shown = Image{image.w, image.h, image.p};
    Handle dc = GetDC(window);
    paint(dc);
    ReleaseDC(window, dc);
    pump();
}
void title(const string& s) { if (window) { wstring t = wide(s); SetWindowTextW(window, t.c_str()); } }

// النص يرسم أبيض على أسود، فتكون السطوع هي درجة التغطية
Image textImage(const string& text, int size, const vector<double>& rgb) {
    wstring w = wide(text);
    Handle dc = CreateCompatibleDC((Handle)nullptr);
    Handle font = CreateFontW(-size * 3 / 4, 0, 0, 0, 400, 0ul, 0ul, 0ul, 1ul, 0ul, 0ul, 4ul, 0ul, (const wchar_t*)L"Segoe UI");
    Handle oldFont = SelectObject(dc, font);
    int extent[2] = {1, size};
    GetTextExtentPoint32W(dc, w.empty() ? (const wchar_t*)L" " : w.c_str(), w.empty() ? 1 : (int)w.size(), (int*)extent);
    int width = max(1, min(extent[0], 8000)), height = max(1, min(extent[1], 1000));
    BitmapHeader b = header(width, height);
    void* bits = nullptr;
    Handle bitmap = CreateDIBSection(dc, (const BitmapHeader*)&b, 0u, &bits, (Handle)nullptr, 0ul);
    Image out = make(width, height, rgb, true);
    if (bitmap && bits) {
        Handle old = SelectObject(dc, bitmap);
        SetTextColor(dc, 0xFFFFFFul);
        SetBkMode(dc, 1);
        TextOutW(dc, 0, 0, w.c_str(), (int)w.size());
        const unsigned* p = (const unsigned*)bits;
        for (size_t k = 0; k < out.a.size(); k++) out.a[k] = (unsigned char)((p[k] >> 8) & 255);
        SelectObject(dc, old);
        DeleteObject(bitmap);
    }
    SelectObject(dc, oldFont);
    DeleteObject(font);
    DeleteDC(dc);
    return out;
}

void sound(const string& path, bool loop) {
    if (path.empty()) { PlaySoundW((const wchar_t*)nullptr, (Handle)nullptr, 0ul); return; }
    wstring w = wide(path);
    if (!PlaySoundW(w.c_str(), (Handle)nullptr, 0x00020000ul | 0x0001ul | 0x0002ul | (loop ? 0x0008ul : 0ul)))
        throw runtime_error("cannot play " + path + " (only .wav files)");
}

void post(const Event& e) {                        // عبر رسائل النافذة الحقيقية
    unsigned long long vk = 0;
    for (unsigned k = 8; k < 256 && !vk; k++) if (virtualKey(k) == e.key) vk = k;
    long long at = (e.x & 0xFFFF) | ((long long)(e.y & 0xFFFF) << 16);
    if (!window || (e.type == KEYDOWN || e.type == KEYUP ? !vk : false)) { push(e); return; }
    if (e.type == QUIT) PostMessageW(window, 0x0010u, 0ull, 0ll);
    else if (e.type == KEYDOWN) PostMessageW(window, 0x0100u, vk, 1ll);
    else if (e.type == KEYUP) PostMessageW(window, 0x0101u, vk, 1ll);
    else if (e.type == MOUSEMOTION) PostMessageW(window, 0x0200u, 0ull, at);
    else if (e.type == MOUSEBUTTONDOWN) PostMessageW(window, e.button == 3 ? 0x0204u : 0x0201u, 0ull, at);
    else if (e.type == MOUSEBUTTONUP) PostMessageW(window, e.button == 3 ? 0x0205u : 0x0202u, 0ull, at);
    else push(e);
}
#else
// لا نافذة خارج ويندوز؛ PRISTERN_HEADLESS=1 للتجربة بلا شاشة
void pump() {}
void openWindow(int, int, const string&) {
    if (!getenv("PRISTERN_HEADLESS")) throw runtime_error("pygame windows work in Pristern on Windows only");
}
void closeWindow() {}
void present(const Image&) {}
void title(const string&) {}
Image textImage(const string& text, int size, const vector<double>& rgb) {   // مربعات بدل الحروف
    int n = (int)characters(text).size(), step = max(2, size / 2);
    Image out = make(max(1, n * step), max(1, size), rgb, true);
    for (int y = size / 4; y < size * 3 / 4; y++)
        for (int x = 0; x < n * step; x++)
            if (x % step < step - 1) out.a[(size_t)y * out.w + x] = 255;
    return out;
}
void sound(const string&, bool) {}
void post(const Event& e) {
    if (e.type == KEYDOWN) down[e.key] = true;
    if (e.type == KEYUP) down[e.key] = false;
    push(e);
}
#endif
}  // namespace pg

Value gameCall(const string& name, const vector<Value>& a) {
    using namespace pg;
    auto num = [&](size_t k) { return (long long)llround(a[k].asReal()); };
    auto tupleOf = [](auto... v) { return formats::tupleValue({Value((long long)v)...}); };
    if (name == "_pg_surface") return Value(keep(make(num(0), num(1), color(a[2]), a[3].truth())));
    if (name == "_pg_load") return Value(keep(loadImage(a[0])));
    if (name == "_pg_size") { Image& s = find(a[0]); return tupleOf(s.w, s.h); }
    if (name == "_pg_free") { surfaces.erase(a[0].asNumber()); return Value(); }
    if (name == "_pg_save") {                      // PNG يحفظ الشفافية
        Image& s = find(a[0]);
        string path = a[1].show();
        if (s.a.empty() || path.size() < 4 || path.substr(path.size() - 4) != ".png") saveImage(s, a[1]);
        else {
            string data = pngFile(s, true);
            ofstream file(filesystem::u8path(path), ios::binary);
            file.write(data.data(), data.size());
            if (!file) throw runtime_error("cannot write file " + path);
        }
        return Value();
    }
    if (name == "_pg_fill") {                      // (سطح، لون، مستطيل أو قائمة فارغة)
        Image& s = find(a[0]);
        vector<double> r = numberList(a[2]);
        if (r.empty()) r = {0, 0, (double)s.w, (double)s.h};
        if (r.size() != 4) throw runtime_error("a rect needs x, y, width, height");
        fillRect(s, llround(r[0]), llround(r[1]), llround(r[2]), llround(r[3]), color(a[1]));
        return Value();
    }
    if (name == "_pg_draw") {                      // (سطح، شكل، أرقام، لون، سمك)
        draw(find(a[0]), a[1].show(), numberList(a[2]), color(a[3]), (int)max(0LL, min(1000LL, num(4))));
        return Value();
    }
    if (name == "_pg_blit") {                      // (الهدف، المصدر، x، y، المنطقة، مفتاح اللون، الشفافية)
        Image& target = find(a[0]);
        const Image& from = find(a[1]);
        vector<double> area = numberList(a[4]), key = numberList(a[5]);
        if (area.empty()) area = {0, 0, (double)from.w, (double)from.h};
        if (area.size() != 4) throw runtime_error("an area needs x, y, width, height");
        blit(target, from, num(2), num(3), llround(area[0]), llround(area[1]), llround(area[2]), llround(area[3]),
             key.empty() ? key : color(a[5]), (int)max(0LL, min(255LL, num(6))));
        return Value();
    }
    if (name == "_pg_get") {
        Image& s = find(a[0]);
        long long x = num(1), y = num(2);
        if (x < 0 || y < 0 || x >= s.w || y >= s.h) throw runtime_error("the pixel is outside the surface");
        size_t at = (size_t)y * s.w + x;
        return tupleOf(s.p[at * 3 + 2], s.p[at * 3 + 1], s.p[at * 3], s.a.empty() ? 255 : s.a[at]);
    }
    if (name == "_pg_change")                       // (سطح، عملية، a، b)
        return Value(keep(change(find(a[0]), a[1].show(), a[2].asReal(), a[3].asReal())));
    if (name == "_pg_text")                         // (نص، حجم، لون)
        return Value(keep(textImage(a[0].show(), (int)max(6LL, min(500LL, num(1))), color(a[2]))));
    if (name == "_pg_window") { checkSize(num(0), num(1)); openWindow((int)num(0), (int)num(1), a[2].show()); return Value(); }
    if (name == "_pg_title") { title(a[0].show()); return Value(); }
    if (name == "_pg_flip") { present(find(a[0])); return Value(); }
    if (name == "_pg_events") {
        cout << flush;
        pump();
        vector<Value> out;
        for (const Event& e : queue)
            out.push_back(Value::List({Value((long long)e.type), Value(e.key), Value((long long)e.x), Value((long long)e.y),
                                       Value((long long)e.button), Value(e.unicode)}));
        queue.clear();
        return Value::List(out);
    }
    if (name == "_pg_post") {                       // (نوع، مفتاح، x، y، زر)
        post({(int)num(0), num(1), (int)num(2), (int)num(3), (int)num(4), ""});
        return Value();
    }
    if (name == "_pg_pressed") {
        pump();
        vector<Value> out;
        for (auto& k : down) if (k.second) out.push_back(Value(k.first));
        return Value::List(out);
    }
    if (name == "_pg_mouse") {
        pump();
        return Value::List({Value((long long)mouseX), Value((long long)mouseY), Value::Bool(buttons[0]),
                            Value::Bool(buttons[1]), Value::Bool(buttons[2])});
    }
    if (name == "_pg_ticks") {
        static const auto start = chrono::steady_clock::now();
        return Value((long long)chrono::duration_cast<chrono::milliseconds>(chrono::steady_clock::now() - start).count());
    }
    if (name == "_pg_delay") {
        long long left = max(0LL, min(600000LL, num(0)));
        while (left > 0) {                          // تبقى النافذة مستجيبة أثناء الانتظار
            long long step = min(10LL, left);
            this_thread::sleep_for(chrono::milliseconds(step));
            left -= step;
            pump();
        }
        return Value();
    }
    if (name == "_pg_sound") { sound(a[0].show(), a[1].truth()); return Value(); }
    if (name == "_pg_quit") {
        closeWindow();
        sound("", false);
        surfaces.clear();
        queue.clear();
        down.clear();
        return Value();
    }
    throw runtime_error("unknown function " + name);
}
