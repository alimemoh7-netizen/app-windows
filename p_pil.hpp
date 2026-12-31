// جزء من مفسر Pristern، يُضمّن من pristern.cpp
// ---------- صور في الذاكرة: أساس مكتبة PIL ----------
map<long long, Image> pictures;
long long pictureCount = 0;

long long keepPicture(Image image) {
    if (pictures.size() >= 200) throw runtime_error("too many images are open (use close())");
    pictures[++pictureCount] = move(image);
    return pictureCount;
}

Image newPicture(long long w, long long h) {
    checkSize(w, h);
    return Image{(int)w, (int)h, vector<unsigned char>((size_t)(w * h) * 3)};
}

vector<double> numberList(const Value& v) {
    if (v.type != Value::LIST) throw runtime_error("a list of numbers is needed");
    vector<double> out;
    for (const Value& x : *v.items) {
        double d = x.asReal();
        if (!(fabs(d) <= 1e6)) throw runtime_error("number too large");
        out.push_back(d);
    }
    return out;
}

void setPixel(Image& image, long long x, long long y, const vector<double>& rgb) {
    if (x < 0 || y < 0 || x >= image.w || y >= image.h) return;
    for (int c = 0; c < 3; c++)
        image.p[((size_t)y * image.w + x) * 3 + c] = (unsigned char)max(0.0, min(255.0, rgb[2 - c]));
}

// رسم شكل: rectangle و ellipse و polygon (تعبئة وإطار) و line
void drawShape(Image& image, const string& shape, vector<double> p, const vector<double>& fill,
               const vector<double>& outline, int width) {
    if ((!fill.empty() && fill.size() != 3) || (!outline.empty() && outline.size() != 3))
        throw runtime_error("a color needs 3 numbers");
    width = max(1, min(width, 1000));
    auto line = [&](double x0, double y0, double x1, double y1, const vector<double>& rgb) {
        double steps = max(fabs(x1 - x0), fabs(y1 - y0));
        int n = (int)min(20000.0, ceil(steps));
        bool flat = fabs(x1 - x0) >= fabs(y1 - y0);      // السمك عمودي على اتجاه الخط
        for (int k = 0; k <= n; k++) {
            double t = n ? (double)k / n : 0;
            long long x = llround(x0 + (x1 - x0) * t), y = llround(y0 + (y1 - y0) * t);
            for (int w = -(width - 1) / 2; w <= width / 2; w++) setPixel(image, x + (flat ? 0 : w), y + (flat ? w : 0), rgb);
        }
    };
    if (shape == "line") {
        for (size_t k = 0; k + 3 < p.size(); k += 2) line(p[k], p[k + 1], p[k + 2], p[k + 3], fill);
        return;
    }
    if (shape == "polygon") {
        size_t n = p.size() / 2;
        if (n < 2) throw runtime_error("a polygon needs points");
        if (!fill.empty())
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
                        setPixel(image, x, y, fill);
            }
        const vector<double>& edge = outline.empty() ? fill : outline;
        if (!edge.empty())
            for (size_t k = 0; k < n; k++) {
                size_t j = (k + 1) % n;
                line(p[k * 2], p[k * 2 + 1], p[j * 2], p[j * 2 + 1], edge);
            }
        return;
    }
    if (p.size() != 4) throw runtime_error("a box needs 4 numbers: x0 y0 x1 y1");
    double x0 = p[0], y0 = p[1], x1 = p[2], y1 = p[3];
    if (x1 < x0 || y1 < y0) throw runtime_error("x1 and y1 must not be less than x0 and y0");
    bool ellipse = shape == "ellipse";
    if (!ellipse && shape != "rectangle") throw runtime_error("unknown shape " + shape);
    double cx = (x0 + x1) / 2, cy = (y0 + y1) / 2, rx = (x1 - x0) / 2 + 0.5, ry = (y1 - y0) / 2 + 0.5;
    auto inside = [&](double x, double y, double shrink) {
        if (ellipse) {
            double a = rx - shrink, b = ry - shrink;
            return a > 0 && b > 0 && (x - cx) * (x - cx) / (a * a) + (y - cy) * (y - cy) / (b * b) <= 1;
        }
        return x >= x0 + shrink && x <= x1 - shrink && y >= y0 + shrink && y <= y1 - shrink;
    };
    for (long long y = max(0LL, (long long)y0); y <= (long long)y1 && y < image.h; y++)
        for (long long x = max(0LL, (long long)x0); x <= (long long)x1 && x < image.w; x++) {
            if (!inside(x, y, 0)) continue;
            if (!outline.empty() && !inside(x, y, width)) setPixel(image, x, y, outline);
            else if (!fill.empty()) setPixel(image, x, y, fill);
        }
}

Image turned(const Image& in, double degrees, bool expand) {
    double a = fmod(degrees, 360) * 3.14159265358979323846 / 180, c = cos(a), s = sin(a);
    if (fabs(c) < 1e-12) c = 0;
    if (fabs(s) < 1e-12) s = 0;
    long long w = in.w, h = in.h;
    if (expand) {
        w = (long long)ceil(fabs(in.w * c) + fabs(in.h * s) - 1e-9);
        h = (long long)ceil(fabs(in.w * s) + fabs(in.h * c) - 1e-9);
    }
    Image out = newPicture(w, h);
    for (long long y = 0; y < h; y++)
        for (long long x = 0; x < w; x++) {          // عكس عقارب الساعة مثل PIL
            double dx = x + 0.5 - w / 2.0, dy = y + 0.5 - h / 2.0;
            long long sx = (long long)floor(dx * c - dy * s + in.w / 2.0 + 1e-9);
            long long sy = (long long)floor(dx * s + dy * c + in.h / 2.0 + 1e-9);
            if (sx >= 0 && sy >= 0 && sx < in.w && sy < in.h)
                copy_n(&in.p[((size_t)sy * in.w + sx) * 3], 3, &out.p[((size_t)y * w + x) * 3]);
        }
    return out;
}

Image resized(const Image& in, long long w, long long h, bool smooth) {
    Image out = newPicture(w, h);
    for (long long y = 0; y < h; y++)
        for (long long x = 0; x < w; x++) {
            double fx = (x + 0.5) * in.w / w, fy = (y + 0.5) * in.h / h;
            for (int k = 0; k < 3; k++) {
                auto at = [&](long long i, long long j) {
                    i = max(0LL, min((long long)in.w - 1, i));
                    j = max(0LL, min((long long)in.h - 1, j));
                    return (double)in.p[((size_t)j * in.w + i) * 3 + k];
                };
                double v;
                if (!smooth) v = at((long long)fx, (long long)fy);
                else {
                    double gx = fx - 0.5, gy = fy - 0.5;
                    long long i = (long long)floor(gx), j = (long long)floor(gy);
                    double u = gx - i, t = gy - j;
                    v = (at(i, j) * (1 - u) + at(i + 1, j) * u) * (1 - t) + (at(i, j + 1) * (1 - u) + at(i + 1, j + 1) * u) * t + 0.5;
                }
                out.p[((size_t)y * w + x) * 3 + k] = (unsigned char)v;
            }
        }
    return out;
}

Value pictureCall(const string& name, const vector<Value>& a) {
    if (name == "_img_new")
        {
        vector<double> rgb = numberList(a[2]);
        if (rgb.size() != 3) throw runtime_error("a color needs 3 numbers");
        Image image = newPicture(a[0].asNumber(), a[1].asNumber());
        for (int y = 0; y < image.h; y++)
            for (int x = 0; x < image.w; x++) setPixel(image, x, y, rgb);
        return Value(keepPicture(move(image)));
    }
    if (name == "_img_open") return Value(keepPicture(loadImage(a[0])));
    auto find = [&](const Value& v) -> Image& {
        auto it = pictures.find(v.asNumber());
        if (it == pictures.end()) throw runtime_error("the image is closed");
        return it->second;
    };
    Image& image = find(a[0]);
    if (name == "_img_close") { pictures.erase(a[0].asNumber()); return Value(); }
    if (name == "_img_save") { saveImage(image, a[1]); return Value(); }
    if (name == "_img_size") return Value::List({Value((long long)image.w), Value((long long)image.h)});
    if (name == "_img_get" || name == "_img_put") {
        long long x = a[1].asNumber(), y = a[2].asNumber();
        if (x < 0 || y < 0 || x >= image.w || y >= image.h) throw runtime_error("the pixel is outside the image");
        if (name == "_img_put") {
            vector<double> rgb = numberList(a[3]);
            if (rgb.size() != 3) throw runtime_error("a color needs 3 numbers");
            setPixel(image, x, y, rgb);
            return Value();
        }
        size_t at = ((size_t)y * image.w + x) * 3;
        Value r = Value::List({Value((long long)image.p[at + 2]), Value((long long)image.p[at + 1]),
                               Value((long long)image.p[at])});
        r.frozen = true;
        return r;
    }
    if (name == "_img_paste") {
        Image source = find(a[1]);                  // نسخة: قد تلصق الصورة على نفسها
        long long x0 = a[2].asNumber(), y0 = a[3].asNumber();
        for (long long y = max(0LL, -y0); y < source.h && y + y0 < image.h; y++)
            for (long long x = max(0LL, -x0); x < source.w && x + x0 < image.w; x++)
                copy_n(&source.p[((size_t)y * source.w + x) * 3], 3, &image.p[((size_t)(y + y0) * image.w + x + x0) * 3]);
        return Value();
    }
    if (name == "_img_draw") {                      // (الصورة، الشكل، الأرقام، التعبئة، الإطار، السمك)
        vector<double> fill = numberList(a[3]), outline = numberList(a[4]);
        if (a[1].show() == "line" && fill.size() != 3) throw runtime_error("a color needs 3 numbers");
        drawShape(image, a[1].show(), numberList(a[2]), fill, outline, (int)a[5].asNumber());
        return Value();
    }
    // _img_op: (الصورة، العملية، الأرقام) تعطي صورة جديدة
    string op = a[1].show();
    vector<double> n = numberList(a[2]);
    auto need = [&](size_t count) { if (n.size() != count) throw runtime_error("wrong values for " + op); };
    if (op == "copy") return Value(keepPicture(image));
    if (op == "gray") {                             // معادلة PIL للتحويل L
        Image out = image;
        for (size_t k = 0; k < out.p.size(); k += 3) {
            int g = (out.p[k] * 7471 + out.p[k + 1] * 38470 + out.p[k + 2] * 19595 + 0x8000) >> 16;
            out.p[k] = out.p[k + 1] = out.p[k + 2] = (unsigned char)g;
        }
        return Value(keepPicture(move(out)));
    }
    if (op == "invert") {
        Image out = image;
        for (auto& v : out.p) v = (unsigned char)(255 - v);
        return Value(keepPicture(move(out)));
    }
    if (op == "blur") return Value(keepPicture(filtered(image, false)));
    if (op == "edges") return Value(keepPicture(filtered(image, true)));
    if (op == "resize") {
        need(3);
        return Value(keepPicture(resized(image, llround(n[0]), llround(n[1]), n[2] != 0)));
    }
    if (op == "rotate") { need(2); return Value(keepPicture(turned(image, n[0], n[1] != 0))); }
    if (op == "crop") {                             // خارج الصورة يبقى أسود مثل PIL
        need(4);
        long long x0 = llround(n[0]), y0 = llround(n[1]);
        Image out = newPicture(llround(n[2]) - x0, llround(n[3]) - y0);
        for (long long y = max(0LL, -y0); y < out.h && y + y0 < image.h; y++)
            for (long long x = max(0LL, -x0); x < out.w && x + x0 < image.w; x++)
                copy_n(&image.p[((size_t)(y + y0) * image.w + x + x0) * 3], 3, &out.p[((size_t)y * out.w + x) * 3]);
        return Value(keepPicture(move(out)));
    }
    if (op == "flip") {
        need(1);
        Image out = image;
        for (int y = 0; y < image.h; y++)
            for (int x = 0; x < image.w; x++) {
                int sx = n[0] == 0 ? image.w - 1 - x : x, sy = n[0] == 0 ? y : image.h - 1 - y;
                copy_n(&image.p[((size_t)sy * image.w + sx) * 3], 3, &out.p[((size_t)y * image.w + x) * 3]);
            }
        return Value(keepPicture(move(out)));
    }
    throw runtime_error("unknown image operation " + op);
}
