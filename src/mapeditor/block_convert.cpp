// Block map (.xp) to xp2 conversion, a C++ port of tools/xp2convert.py
// (default mode, without --union).  Keep both in sync.

#include "block_convert.h"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <sstream>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace xpe {

namespace {

// --- constants from src/common/{click,const}.h, src/server/serverconst.h ---
constexpr int BLOCK_SZ = 35;
constexpr int CLICK_SHIFT = 6;
constexpr int BLOCK = BLOCK_SZ << CLICK_SHIFT;     // BLOCK_CLICKS (2240)
constexpr int RES = 128;
constexpr int DIR_RIGHT = 0, DIR_UP = RES / 4, DIR_LEFT = RES / 2, DIR_DOWN = 3 * RES / 4;
constexpr double GRAVS_POWER = 2.7;
constexpr int GRAV_RANGE = 10;
constexpr int WORMHOLE_RADIUS = BLOCK / 2 - 1;
constexpr int POLYGON_MAX_OFFSET = 30000;
constexpr int STYLE_INVISIBLE = 1 << 2;
constexpr int STYLE_INVISIBLE_RADAR = 1 << 3;

struct EdgeStyle { const char* id; int width; unsigned color; };
struct PolyStyle { const char* id; unsigned color; const char* edge; int flags; };

// The colours follow what the old block map client draws by default.
constexpr EdgeStyle kEdgeStyles[] = {
    {"wall_es", -1, 0x6FC6EF},     {"decor_es", -1, 0xBB7700},    {"treasure_es", -1, 0xFF0000},
    {"target_es", 3, 0xFF3A27},    {"cannon_es", 3, 0xFFFFFF},    {"destroyed_es", 3, 0xFF0000},
    {"wormhole_es", -1, 0x00FFFF}, {"fa_es", 2, 0xFF1F00},
};
constexpr PolyStyle kPolyStyles[] = {
    {"wall_ps", 0x4E7CFF, "wall_es", 0},
    {"decor_ps", 0xBB7700, "decor_es", 0},
    {"treasure_ps", 0xFF0000, "treasure_es", 0},
    {"target_ps", 0x33BB44, "target_es", 0},
    {"cannon_ps", 0xFFFFFF, "cannon_es", 0},
    {"destroyed_ps", 0xFF0000, "destroyed_es", STYLE_INVISIBLE | STYLE_INVISIBLE_RADAR},
    {"wormhole_ps", 0x00FFFF, "wormhole_es", STYLE_INVISIBLE_RADAR},
    {"fa_ps", 0xCF1F00, "fa_es", 0},
};

const char* DefaultEdge(const std::string& poly_style) {
    for (const auto& p : kPolyStyles)
        if (poly_style == p.id) return p.edge;
    return nullptr;
}

// block shapes (src/common/xpmap.h)
enum class Kind { None, F, LU, LD, RU, RD };

Kind WallKind(char c) {
    switch (c) {
    case 'x': case '#': return Kind::F;
    case 's': return Kind::LU;
    case 'w': return Kind::LD;
    case 'a': return Kind::RU;
    case 'q': return Kind::RD;
    default: return Kind::None;
    }
}

Kind DecorKind(char c) {
    switch (c) {
    case 'b': return Kind::F;
    case 'h': return Kind::LU;
    case 'y': return Kind::LD;
    case 'g': return Kind::RU;
    case 't': return Kind::RD;
    default: return Kind::None;
    }
}

using KindFn = Kind (*)(char);

// Which faces of a block are completely solid (the diagonal is not a face).
bool SolidFace(Kind k, char face) {
    switch (k) {
    case Kind::F: return true;
    case Kind::RU: return face == 'T' || face == 'R';
    case Kind::RD: return face == 'B' || face == 'R';
    case Kind::LU: return face == 'L' || face == 'T';
    case Kind::LD: return face == 'L' || face == 'B';
    default: return false;
    }
}

struct Grav { int x, y; const char* type; double force; };

bool GravOf(char c, const char** type, double* force) {
    switch (c) {
    case '+': *type = "pos";    *force = -GRAVS_POWER; return true;
    case '-': *type = "neg";    *force = GRAVS_POWER;  return true;
    case '>': *type = "cwise";  *force = GRAVS_POWER;  return true;
    case '<': *type = "acwise"; *force = -GRAVS_POWER; return true;
    case 'i': *type = "up";     *force = GRAVS_POWER;  return true;
    case 'm': *type = "down";   *force = -GRAVS_POWER; return true;
    case 'k': *type = "right";  *force = GRAVS_POWER;  return true;
    case 'j': *type = "left";   *force = -GRAVS_POWER; return true;
    default: return false;
    }
}

int Mod(int a, int b) { return ((a % b) + b) % b; }

std::string Trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) b++;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) e--;
    return s.substr(b, e - b);
}

std::string Lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::vector<std::string> SplitLines(const std::string& text) {
    std::vector<std::string> out;
    size_t pos = 0;
    for (;;) {
        size_t nl = text.find('\n', pos);
        std::string line = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        out.push_back(std::move(line));
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    return out;
}

// --------------------------------------------------------------------------
// .xp parsing (see src/server/fileparser.c)
// --------------------------------------------------------------------------

struct Options {
    std::vector<std::pair<std::string, std::string>> list;  // (name, value) in first-seen order
    std::unordered_map<std::string, size_t> index;          // lower case name -> list index
    std::unordered_map<std::string, std::string> macros;

    void Set(const std::string& name, const std::string& value) {
        const std::string key = Lower(name);
        auto it = index.find(key);
        if (it != index.end()) list[it->second] = {name, value};   // later duplicates win
        else {
            index[key] = list.size();
            list.emplace_back(name, value);
        }
    }
    const std::string* Get(const std::string& name) const {
        auto it = index.find(Lower(name));
        return it == index.end() ? nullptr : &list[it->second].second;
    }
    bool Bool(const char* name, bool def = false) const {
        const std::string* v = Get(name);
        if (!v) return def;
        const std::string s = Lower(Trim(*v));
        return s == "yes" || s == "true" || s == "on" || s == "1";
    }
    double Real(const char* name, double def) const {
        const std::string* v = Get(name);
        if (!v) return def;
        const std::string s = Trim(*v);
        char* end = nullptr;
        double d = std::strtod(s.c_str(), &end);
        return (s.empty() || *end) ? def : d;
    }

    void Run(const std::vector<std::string>& lines, int depth = 0) {
        if (depth > 16) return;     // recursive macros
        size_t i = 0;
        while (i < lines.size()) {
            const std::string& line = lines[i++];
            size_t b = line.find_first_not_of(" \t\f\v");
            if (b == std::string::npos || line[b] == '#') continue;
            const size_t colon = line.find(':', b);
            if (colon == std::string::npos) continue;
            std::string name;
            for (size_t k = b; k < colon; k++)
                if (!std::isspace(static_cast<unsigned char>(line[k]))) name += line[k];
            if (name.empty() || !std::isalpha(static_cast<unsigned char>(name[0]))) continue;
            // a '#' ends the value, except inside a multiline block
            std::string v = line.substr(colon + 1);
            v = Trim(v.substr(0, v.find('#')));
            bool is_define = false;
            if (name == "define") {
                const size_t sp = v.find(' ');
                name = v.substr(0, sp);
                v = sp == std::string::npos ? std::string() : Trim(v.substr(sp + 1));
                is_define = true;
            }
            if (v.rfind("\\override:", 0) == 0) v = Trim(v.substr(10));
            if (v.rfind("\\multiline:", 0) == 0) {
                const std::string delim = Trim(v.substr(11));
                std::string body;
                bool first = true;
                while (i < lines.size() && lines[i] != delim) {
                    if (!first) body += '\n';
                    body += lines[i++];
                    first = false;
                }
                i++;    // skip the delimiter
                v = body;
            }
            if (is_define) macros[name] = v;
            else if (name == "expand") {
                auto it = macros.find(v);
                if (it != macros.end()) Run(SplitLines(it->second), depth + 1);
            } else Set(name, v);
        }
    }
};

struct Grid {
    int w = 0, h = 0;
    std::vector<char> cells;
    char& at(int x, int y) { return cells[size_t(x) * size_t(h) + size_t(y)]; }
    char at(int x, int y) const { return cells[size_t(x) * size_t(h) + size_t(y)]; }

    // rows: text rows, top row first
    Grid(int w_, int h_, const std::vector<std::string>& rows, bool border)
        : w(w_), h(h_), cells(size_t(w_) * size_t(h_), ' ') {
        const int iw = border ? w - 2 : w, ih = border ? h - 2 : h, off = border ? 1 : 0;
        for (int r = 0; r < ih; r++) {
            const std::string empty;
            const std::string& line = r < int(rows.size()) ? rows[size_t(r)] : empty;
            for (int x = 0; x < iw; x++)
                at(x + off, h - 1 - off - r) = x < int(line.size()) ? line[size_t(x)] : ' ';
        }
        if (border) {
            for (int x = 0; x < w; x++) at(x, 0) = at(x, h - 1) = 'x';
            for (int y = 0; y < h; y++) at(0, y) = at(w - 1, y) = 'x';
        }
    }
};

// --------------------------------------------------------------------------
// helpers
// --------------------------------------------------------------------------

// XML escape; the .xp text is Latin-1, the XML is read as UTF-8.
std::string Esc(const std::string& s) {
    std::string o;
    for (char ch : s) {
        const unsigned char c = static_cast<unsigned char>(ch);
        switch (c) {
        case '&': o += "&amp;"; break;
        case '<': o += "&lt;"; break;
        case '>': o += "&gt;"; break;
        case '"': o += "&quot;"; break;
        case '\n': o += "&#10;"; break;
        case '\t': o += "&#9;"; break;
        default:
            if (c < 0x20) break;
            if (c < 0x80) o += ch;
            else {
                o += char(0xC0 | (c >> 6));
                o += char(0x80 | (c & 0x3F));
            }
        }
    }
    return o;
}

std::string Num(double v) {
    char b[32];
    auto r = std::to_chars(b, b + sizeof(b), v);
    return std::string(b, r.ptr);
}

struct Pt {
    int x, y;
    bool internal = false;   // hidden edge ending at this vertex
};

// pts[0] is the start point, the rest are absolute vertices.  The server keeps
// an edge style until it is changed, so the default style of the polygon is
// switched back on explicitly after an internal edge.
std::string Polygon(const std::vector<Pt>& pts, const std::string& style, const std::string& children = "") {
    std::ostringstream o;
    o << "<Polygon x=\"" << pts[0].x << "\" y=\"" << pts[0].y << "\" style=\"" << style << "\">";
    if (!children.empty()) o << '\n' << children;
    const char* def = DefaultEdge(style);
    const std::string deflt = def ? def : "";
    std::string cur = deflt;
    int cx = pts[0].x, cy = pts[0].y;
    for (size_t i = 1; i < pts.size(); i++) {
        const int dx = pts[i].x - cx, dy = pts[i].y - cy;
        if (dx || dy) {
            const std::string want = pts[i].internal ? "internal" : deflt;
            o << "\n<Offset x=\"" << dx << "\" y=\"" << dy << '"';
            if (want != cur) {
                o << " style=\"" << want << '"';
                cur = want;
            }
            o << "/>";
        }
        cx = pts[i].x;
        cy = pts[i].y;
    }
    o << "\n</Polygon>";
    return o.str();
}

std::vector<Pt> BlockPolygonPts(int bx, int by) {
    const int x0 = bx * BLOCK, y0 = by * BLOCK, e = BLOCK - 1;
    return {{x0, y0}, {x0 + e, y0}, {x0 + e, y0 + e}, {x0, y0 + e}, {x0, y0}};
}

void BlockCenter(int bx, int by, int& cx, int& cy) {
    cx = bx * BLOCK + BLOCK / 2;
    cy = by * BLOCK + BLOCK / 2;
}

struct WallCtx {
    const Grid* grid = nullptr;     // null: no hidden faces
    KindFn kinds = nullptr;
    bool wrap = false;
    bool exact = false;
};

// Is the face of block (bx, by) covered by a solid neighbour?  The old client
// only draws a wall face if the neighbouring block has no solid face on the
// opposite side; such covered faces become 'internal' polygon edges.
bool FaceHidden(const WallCtx& c, int bx, int by, int dx, int dy, char face) {
    int nx = bx + dx, ny = by + dy;
    if (c.wrap) {
        nx = Mod(nx, c.grid->w);
        ny = Mod(ny, c.grid->h);
    } else if (nx < 0 || nx >= c.grid->w || ny < 0 || ny >= c.grid->h) {
        return false;
    }
    return SolidFace(c.kinds(c.grid->at(nx, ny)), face);
}

std::string WallPoly(int bx, int by, Kind startk, Kind endk, int n, const std::string& style, const WallCtx& c) {
    if (n < 1) return {};
    const int d = c.exact ? 0 : 1;     // decor blocks touch exactly, no gap on the radar
    const int e = BLOCK - d;
    int p[4][2] = {{bx * BLOCK, (by + 1) * BLOCK - d},
                   {bx * BLOCK, by * BLOCK},
                   {(bx + n) * BLOCK - d, by * BLOCK},
                   {(bx + n) * BLOCK - d, (by + 1) * BLOCK - d}};
    if (startk == Kind::RU) p[1][0] += e;
    else if (startk == Kind::RD) p[0][0] += e;
    if (endk == Kind::LU) p[2][0] -= e;
    else if (endk == Kind::LD) p[3][0] -= e;

    if (!c.grid) {
        std::vector<Pt> pts = {{p[0][0], p[0][1]}, {p[1][0], p[1][1]}, {p[2][0], p[2][1]},
                               {p[3][0], p[3][1]}, {p[0][0], p[0][1]}};
        if (c.exact) {
            // start at the lower left vertex: with exact block sizes the upper
            // left one can lie on the map border, outside the map
            pts = {pts[1], pts[2], pts[3], pts[4], pts[1]};
        }
        return Polygon(pts, style);
    }

    auto hid = [&](int dx, int dy, char face, int j = 0) { return FaceHidden(c, bx + j, by, dx, dy, face); };

    // block ranges covered by the bottom and top edges
    const int b0 = startk == Kind::RU ? 1 : 0;
    const int b1 = endk == Kind::LU ? n - 2 : n - 1;
    const int t0 = startk == Kind::RD ? 1 : 0;
    const int t1 = endk == Kind::LD ? n - 2 : n - 1;

    std::vector<Pt> pts = {{p[0][0], p[0][1]}};
    // left face (or the diagonal of an RU/RD start block)
    const bool left = (startk == Kind::F || startk == Kind::LU || startk == Kind::LD) && hid(-1, 0, 'R');
    pts.push_back({p[1][0], p[1][1], left});
    // bottom edge, left to right
    bool cur = false;
    for (int j = b0; j <= b1; j++) {
        const bool st = hid(0, -1, 'T', j);
        if (j > b0 && st != cur) pts.push_back({bx * BLOCK + j * BLOCK, p[1][1], cur});
        cur = st;
    }
    pts.push_back({p[2][0], p[2][1], cur});
    // right face (or the diagonal of an LU/LD end block)
    const bool right = (endk == Kind::F || endk == Kind::RU || endk == Kind::RD) && hid(n, 0, 'L');
    pts.push_back({p[3][0], p[3][1], right});
    // top edge, right to left
    cur = false;
    for (int j = t1; j >= t0; j--) {
        const bool st = hid(0, 1, 'B', j);
        if (j < t1 && st != cur) pts.push_back({bx * BLOCK + (j + 1) * BLOCK, p[0][1], cur});
        cur = st;
    }
    pts.push_back({p[0][0], p[0][1], cur});
    return Polygon(pts, style);
}

// Port of Xpmap_walls_to_polygons().  With merge=false every block becomes its
// own polygon (decor, whose block edges are visible in the old client).  With
// hide=true wall faces covered by a solid neighbour become 'internal' edges.
std::vector<std::string> WallsToPolygons(const Grid& grid, KindFn kinds, const std::string& style, bool merge,
                                         bool hide, bool wrap, bool exact) {
    std::vector<std::string> out;
    const int maxblocks = merge ? POLYGON_MAX_OFFSET / BLOCK : 1;
    WallCtx ctx;
    ctx.grid = hide ? &grid : nullptr;
    ctx.kinds = kinds;
    ctx.wrap = wrap;
    ctx.exact = exact;
    const WallCtx single;   // lone LU/LD blocks: no grid, not exact (as in the server)
    auto emit = [&](std::string s) {
        if (!s.empty()) out.push_back(std::move(s));
    };
    for (int y = grid.h - 1; y >= 0; y--) {
        bool inside = false;
        int x0 = 0, n = 0;
        Kind startk = Kind::None, endk = Kind::None;
        auto flush = [&] { emit(WallPoly(x0, y, startk, endk, n, style, ctx)); };
        for (int x = 0; x < grid.w; x++) {
            const Kind k = kinds(grid.at(x, y));
            if (!inside) {
                if (k == Kind::F || k == Kind::RU || k == Kind::RD) {
                    x0 = x;
                    startk = endk = k;
                    n = 1;
                    inside = true;
                } else if (k == Kind::LU || k == Kind::LD) {
                    emit(WallPoly(x, y, k, k, 1, style, single));
                }
            } else {
                if (k == Kind::F) {
                    n++;
                    endk = k;
                } else if (k == Kind::RU || k == Kind::RD) {
                    flush();
                    x0 = x;
                    startk = endk = k;
                    n = 1;
                } else if (k == Kind::LU || k == Kind::LD) {
                    n++;
                    endk = k;
                    flush();
                    inside = false;
                } else {
                    flush();
                    inside = false;
                }
            }
            if (inside && n == maxblocks) {
                flush();
                inside = false;
            }
        }
        if (inside) flush();
    }
    return out;
}

// --------------------------------------------------------------------------
// gravity / base direction (src/server/gravity.c, xpmap.c)
// --------------------------------------------------------------------------

void ComputeGravity(const Grid& grid, const std::vector<Grav>& gravs, const Options& opts, bool wrap,
                    std::vector<double>& gx, std::vector<double>& gy) {
    const int w = grid.w, h = grid.h;
    gx.assign(size_t(w) * size_t(h), 0.0);
    gy.assign(size_t(w) * size_t(h), 0.0);
    auto I = [h](int x, int y) { return size_t(x) * size_t(h) + size_t(y); };
    const double g = opts.Real("gravity", 0.0);
    const int pw = w * BLOCK_SZ, ph = h * BLOCK_SZ;
    auto wrap_d = [wrap](int d, int size) {
        if (!wrap) return d;
        if (d < -(size / 2)) d += size;
        else if (d > size / 2) d -= size;
        return d;
    };

    if (!opts.Bool("gravityPointSource")) {
        const double th = opts.Real("gravityAngle", 90.0) * M_PI / 180.0;
        const double fx = std::cos(th) * g, fy = std::sin(th) * g;
        std::fill(gx.begin(), gx.end(), fx);
        std::fill(gy.begin(), gy.end(), fy);
    } else {
        int px = 0, py = 0;
        if (const std::string* v = opts.Get("gravityPoint")) {
            const size_t comma = v->find(',');
            if (comma != std::string::npos) {
                const std::string a = Trim(v->substr(0, comma)), b = Trim(v->substr(comma + 1));
                char *ea = nullptr, *eb = nullptr;
                const long lx = std::strtol(a.c_str(), &ea, 10), ly = std::strtol(b.c_str(), &eb, 10);
                if (!a.empty() && !b.empty() && !*ea && !*eb) {
                    px = int(lx);
                    py = int(ly);
                }
            }
        }
        const bool cw = opts.Bool("gravityClockwise");
        const bool acw = opts.Bool("gravityAnticlockwise");
        for (int x = 0; x < w; x++) {
            const int dx = wrap_d((x - px) * BLOCK_SZ, pw);
            for (int y = 0; y < h; y++) {
                const int dy = wrap_d((y - py) * BLOCK_SZ, ph);
                if (dx == 0 && dy == 0) continue;
                const double s = g / std::hypot(double(dx), double(dy));
                if (cw) { gx[I(x, y)] = dy * s; gy[I(x, y)] = -dx * s; }
                else if (acw) { gx[I(x, y)] = -dy * s; gy[I(x, y)] = dx * s; }
                else { gx[I(x, y)] = dx * s; gy[I(x, y)] = dy * s; }
            }
        }
    }

    auto tab = [](int ax, int ay, double& vx, double& vy) {
        if (ax == 0 && ay == 0) { vx = vy = 0.0; return; }
        const double s = std::pow(double(ax * ax + ay * ay), -1.5);
        vx = ax * s;
        vy = ay * s;
    };

    for (const Grav& gr : gravs) {
        const std::string typ = gr.type;
        int lo_x = 0, hi_x = w - 1, lo_y = 0, hi_y = h - 1;
        if (wrap) {
            lo_x -= std::min(GRAV_RANGE, w);
            hi_x += std::min(GRAV_RANGE, w);
            lo_y -= std::min(GRAV_RANGE, h);
            hi_y += std::min(GRAV_RANGE, h);
        }
        for (int xi = std::max(gr.x - GRAV_RANGE, lo_x); xi <= std::min(gr.x + GRAV_RANGE, hi_x); xi++) {
            const int dx = gr.x - xi;
            const double fx = dx < 0 ? -gr.force : gr.force;
            const int ax = std::abs(dx);
            const int mx = Mod(xi, w);
            for (int yi = std::max(gr.y - GRAV_RANGE, lo_y); yi <= std::min(gr.y + GRAV_RANGE, hi_y); yi++) {
                const int dy = gr.y - yi;
                const double fy = dy < 0 ? -gr.force : gr.force;
                const int my = Mod(yi, h);
                const size_t k = I(mx, my);
                if (dx || dy) {
                    double vx, vy;
                    tab(ax, std::abs(dy), vx, vy);
                    if (typ == "cwise" || typ == "acwise") {
                        gx[k] -= fy * vy;
                        gy[k] += fx * vx;
                    } else if (typ == "up" || typ == "down") {
                        gy[k] += gr.force * vx;
                    } else if (typ == "right" || typ == "left") {
                        gx[k] += gr.force * vy;
                    } else {
                        gx[k] += fx * vx;
                        gy[k] += fy * vy;
                    }
                } else {
                    if (typ == "up" || typ == "down") gy[k] += gr.force;
                    else if (typ == "left" || typ == "right") gx[k] += gr.force;
                }
            }
        }
    }
}

int BaseDirection(const Grid& grid, int bx, int by, double gx, double gy, bool wrap) {
    int d;
    if (gx == 0.0 && gy == 0.0) {
        d = DIR_UP;
    } else {
        const double a = std::atan2(-gy, -gx) * RES / (2 * M_PI);
        d = Mod(int(a + 0.5), RES);
        d = ((d + RES / 8) / (RES / 4)) * (RES / 4) % RES;
    }
    int att = -1;
    const int w = grid.w, h = grid.h;
    struct Check { int dir; bool at_edge; char wrapped; bool inner; char direct; };
    const Check checks[] = {
        {DIR_UP, by == h - 1, grid.at(bx, 0), by < h - 1, by < h - 1 ? grid.at(bx, by + 1) : '\0'},
        {DIR_DOWN, by == 0, grid.at(bx, h - 1), by > 0, by > 0 ? grid.at(bx, by - 1) : '\0'},
        {DIR_RIGHT, bx == w - 1, grid.at(0, by), bx < w - 1, bx < w - 1 ? grid.at(bx + 1, by) : '\0'},
        {DIR_LEFT, bx == 0, grid.at(w - 1, by), bx > 0, bx > 0 ? grid.at(bx - 1, by) : '\0'},
    };
    for (const Check& c : checks) {
        if (c.at_edge && c.wrapped == '$' && wrap && (att == -1 || d == c.dir)) att = c.dir;
        if (c.inner && c.direct == '$' && (att == -1 || d == c.dir)) att = c.dir;
    }
    return att != -1 ? att : d;
}

bool ParseInt(const std::string* v, int& out) {
    if (!v) return false;
    const std::string s = Trim(*v);
    char* end = nullptr;
    const long l = std::strtol(s.c_str(), &end, 10);    // lenient like atoi(): "400;" is 400
    if (end == s.c_str()) return false;
    out = int(l);
    return true;
}

} // namespace

// --------------------------------------------------------------------------
// conversion
// --------------------------------------------------------------------------

bool ConvertBlockMap(const std::string& text, std::string& xml, std::string& error) {
    Options opts;
    opts.Run(SplitLines(text));
    const std::string* mapdata = opts.Get("mapData");
    if (!mapdata) {
        error = "No mapData found; this is neither an xp2 nor a block map.";
        return false;
    }
    int w = 0, h = 0;
    if (!ParseInt(opts.Get("mapWidth"), w) || !ParseInt(opts.Get("mapHeight"), h) || w <= 0 || h <= 0 ||
        w > 10000 || h > 10000) {
        error = "Block map: mapWidth/mapHeight missing or invalid.";
        return false;
    }
    const bool border = opts.Bool("extraBorder");
    if (border) {
        w += 2;
        h += 2;
    }
    const Grid grid(w, h, SplitLines(*mapdata), border);

    const bool teamplay = opts.Bool("teamPlay");
    const bool team_cannons = opts.Bool("teamCannons");
    const bool timing = opts.Bool("timing") || opts.Bool("race");
    const bool wrap = opts.Bool("edgeWrap");

    // pass 1: collect objects in server order (x outer, y inner)
    struct Base { int x, y, team; };
    struct Cannon { int x, y, dir; };
    struct Treasure { int x, y; bool empty; };
    struct Worm { int x, y; const char* type; };
    struct Cp { int index, x, y; };
    std::vector<Base> bases;
    std::vector<Grav> gravs;
    std::vector<Cannon> cannons;
    std::vector<Treasure> treasures;
    std::vector<Worm> worms;
    std::vector<Cp> checks;
    std::vector<std::pair<int, int>> targets, fuels, frics, itemcs, astcs;
    for (int x = 0; x < w; x++) {
        for (int y = 0; y < h; y++) {
            const char c = grid.at(x, y);
            const char* gt;
            double gf;
            switch (c) {
            case 'r': cannons.push_back({x, y, DIR_UP}); break;
            case 'd': cannons.push_back({x, y, DIR_LEFT}); break;
            case 'f': cannons.push_back({x, y, DIR_RIGHT}); break;
            case 'c': cannons.push_back({x, y, DIR_DOWN}); break;
            case '#': fuels.emplace_back(x, y); break;
            case '*': case '^': treasures.push_back({x, y, c == '^'}); break;
            case '!': targets.emplace_back(x, y); break;
            case '%': itemcs.emplace_back(x, y); break;
            case '&': astcs.emplace_back(x, y); break;
            case '_': bases.push_back({x, y, 0}); break;
            case '@': worms.push_back({x, y, "normal"}); break;
            case '(': worms.push_back({x, y, "in"}); break;
            case ')': worms.push_back({x, y, "out"}); break;
            case 'z': frics.emplace_back(x, y); break;
            default:
                if (c >= '0' && c <= '9') bases.push_back({x, y, c - '0'});
                else if (GravOf(c, &gt, &gf)) gravs.push_back({x, y, gt, gf});
                else if (c >= 'A' && c <= 'Z') checks.push_back({c - 'A', x, y});
            }
        }
    }

    std::vector<double> gx, gy;
    ComputeGravity(grid, gravs, opts, wrap, gx, gy);

    auto closest_team = [&](int cx, int cy) {
        if (!teamplay) return -1;
        double best = -1;
        int team = -1;
        const double pw = double(w) * BLOCK, ph = double(h) * BLOCK;
        for (const Base& b : bases) {
            int px, py;
            BlockCenter(b.x, b.y, px, py);
            double dx = cx - px, dy = cy - py;
            if (wrap) {
                dx = std::min(std::fabs(dx), pw - std::fabs(dx));
                dy = std::min(std::fabs(dy), ph - std::fabs(dy));
            }
            const double d = std::hypot(dx, dy);
            if (best < 0 || d < best) {
                best = d;
                team = b.team;
            }
        }
        return team;
    };
    auto team_attr = [](int team) { return team < 0 ? std::string() : " team=\"" + std::to_string(team) + "\""; };

    std::set<std::string> used;
    std::vector<std::string> out;
    auto append = [&out](std::vector<std::string> v) {
        for (auto& s : v) out.push_back(std::move(s));
    };
    const std::string destroyed = "<Style state=\"destroyed\" id=\"destroyed_ps\"/>";

    // walls
    used.insert("wall_ps");
    append(WallsToPolygons(grid, WallKind, "wall_ps", true, true, wrap, false));

    // decor
    std::vector<std::string> decor = WallsToPolygons(grid, DecorKind, "decor_ps", false, false, wrap, true);
    if (!decor.empty()) {
        used.insert("decor_ps");
        out.push_back("<Decor>");
        append(std::move(decor));
        out.push_back("</Decor>");
    }

    // treasures: goal polygons (+ ball)
    for (const Treasure& t : treasures) {
        int cx, cy;
        BlockCenter(t.x, t.y, cx, cy);
        const int team = closest_team(cx, cy);
        const int x0 = cx - BLOCK / 2, y0 = cy - BLOCK / 2;
        std::vector<Pt> pts = {{x0, y0}, {x0 + BLOCK - 1, y0}};
        const int r = BLOCK / 2 - 1, n = 12;
        for (int i = 0; i < n; i++) {
            const double a = double(i) / (n - 1) * M_PI;
            pts.push_back({int(cx + r * std::cos(a)), int(cy + r * std::sin(a))});
        }
        pts.push_back(pts[0]);
        used.insert("treasure_ps");
        const std::string poly = Polygon(pts, "treasure_ps");
        out.push_back("<BallTarget" + team_attr(team) + ">\n" + poly + "\n</BallTarget>");
        out.push_back("<BallArea>\n" + poly + "\n</BallArea>");
        if (!t.empty)
            out.push_back("<Ball" + team_attr(team) + " x=\"" + std::to_string(cx) + "\" y=\"" +
                          std::to_string(cy) + "\"/>");
    }

    // targets
    for (const auto& [bx, by] : targets) {
        int cx, cy;
        BlockCenter(bx, by, cx, cy);
        used.insert("target_ps");
        used.insert("destroyed_ps");
        out.push_back("<Target" + team_attr(closest_team(cx, cy)) + " x=\"" + std::to_string(cx) + "\" y=\"" +
                      std::to_string(cy) + "\">\n" + Polygon(BlockPolygonPts(bx, by), "target_ps", destroyed) +
                      "\n</Target>");
    }

    // cannons
    for (const Cannon& c : cannons) {
        double fx, fy;
        switch (c.dir) {
        case DIR_UP: fx = 0.5; fy = 0.333; break;
        case DIR_LEFT: fx = 0.667; fy = 0.5; break;
        case DIR_RIGHT: fx = 0.333; fy = 0.5; break;
        default: fx = 0.5; fy = 0.667; break;
        }
        const int px = int((c.x + fx) * BLOCK), py = int((c.y + fy) * BLOCK);
        const int x0 = c.x * BLOCK, y0 = c.y * BLOCK, e = BLOCK - 1;
        Pt p1, p2;
        if (c.dir == DIR_RIGHT) { p1 = {x0, y0 + e}; p2 = {x0, y0}; }
        else if (c.dir == DIR_UP) { p1 = {x0, y0}; p2 = {x0 + e, y0}; }
        else if (c.dir == DIR_LEFT) { p1 = {x0 + e, y0}; p2 = {x0 + e, y0 + e}; }
        else { p1 = {x0 + e, y0 + e}; p2 = {x0, y0 + e}; }
        used.insert("cannon_ps");
        used.insert("destroyed_ps");
        const std::string poly = Polygon({{px, py}, p1, p2, {px, py}}, "cannon_ps", destroyed);
        const int team = team_cannons ? closest_team(px, py) : -1;
        out.push_back("<Cannon" + team_attr(team) + " x=\"" + std::to_string(px) + "\" y=\"" + std::to_string(py) +
                      "\" dir=\"" + std::to_string(c.dir) + "\">\n" + poly + "\n</Cannon>");
    }

    // wormholes
    for (const Worm& wh : worms) {
        int cx, cy;
        BlockCenter(wh.x, wh.y, cx, cy);
        std::string body;
        if (std::string(wh.type) != "out") {
            std::vector<Pt> pts;
            for (int i = 0; i < 12; i++) {
                const double a = i / 12.0 * 2 * M_PI;
                pts.push_back({int(cx + WORMHOLE_RADIUS * std::cos(a)), int(cy + WORMHOLE_RADIUS * std::sin(a))});
            }
            pts.push_back(pts[0]);
            used.insert("wormhole_ps");
            body = "\n" + Polygon(pts, "wormhole_ps");
        }
        out.push_back("<Wormhole x=\"" + std::to_string(cx) + "\" y=\"" + std::to_string(cy) + "\" type=\"" +
                      wh.type + "\">" + body + "\n</Wormhole>");
    }

    // friction areas
    const double fric = opts.Real("blockFriction", 0.0);
    for (const auto& [bx, by] : frics) {
        used.insert("fa_ps");
        out.push_back("<FrictionArea friction=\"" + Num(fric) + "\">\n" + Polygon(BlockPolygonPts(bx, by), "fa_ps") +
                      "\n</FrictionArea>");
    }

    // point objects
    auto at = [](int bx, int by) {
        int cx, cy;
        BlockCenter(bx, by, cx, cy);
        return " x=\"" + std::to_string(cx) + "\" y=\"" + std::to_string(cy) + "\"";
    };
    for (const Grav& g : gravs)
        out.push_back("<Grav" + at(g.x, g.y) + " type=\"" + g.type + "\" force=\"" + Num(g.force) + "\"/>");
    for (const auto& [bx, by] : fuels) {
        int cx, cy;
        BlockCenter(bx, by, cx, cy);
        out.push_back("<Fuel" + team_attr(closest_team(cx, cy)) + at(bx, by) + "/>");
    }
    for (const Base& b : bases) {
        const size_t k = size_t(b.x) * size_t(h) + size_t(b.y);
        const int d = BaseDirection(grid, b.x, b.y, gx[k], gy[k], wrap);
        out.push_back("<Base team=\"" + std::to_string(b.team) + "\"" + at(b.x, b.y) + " dir=\"" +
                      std::to_string(d) + "\"/>");
    }
    for (const auto& [bx, by] : itemcs) out.push_back("<ItemConcentrator" + at(bx, by) + "/>");
    for (const auto& [bx, by] : astcs) out.push_back("<AsteroidConcentrator" + at(bx, by) + "/>");
    if (timing) {
        std::sort(checks.begin(), checks.end(),
                  [](const Cp& a, const Cp& b) { return std::tie(a.index, a.x, a.y) < std::tie(b.index, b.x, b.y); });
        for (const Cp& c : checks) out.push_back("<Check" + at(c.x, c.y) + "/>");
    }

    // assemble
    std::ostringstream o;
    o << "<XPilotMap version=\"1.1\">\n<GeneralOptions>\n";
    for (const auto& [name, value] : opts.list) {
        const std::string key = Lower(name);
        if (key == "mapdata" || key == "mapwidth" || key == "mapheight" || key == "extraborder") continue;
        o << "<Option name=\"" << Esc(name) << "\" value=\"" << Esc(value) << "\"/>\n";
    }
    o << "<Option name=\"mapwidth\" value=\"" << w * BLOCK_SZ << "\"/>\n";
    o << "<Option name=\"mapheight\" value=\"" << h * BLOCK_SZ << "\"/>\n";
    o << "</GeneralOptions>\n";
    for (const auto& es : kEdgeStyles) {
        bool needed = false;
        for (const auto& ps : kPolyStyles)
            if (used.count(ps.id) && std::string(ps.edge) == es.id) needed = true;
        if (!needed) continue;
        char b[160];
        std::snprintf(b, sizeof(b), "<Edgestyle id=\"%s\" width=\"%d\" color=\"%06X\" style=\"0\"/>\n", es.id,
                      es.width, es.color);
        o << b;
    }
    for (const auto& ps : kPolyStyles) {
        if (!used.count(ps.id)) continue;
        char b[160];
        std::snprintf(b, sizeof(b), "<Polystyle id=\"%s\" color=\"%06X\" defedge=\"%s\" flags=\"%d\"/>\n", ps.id,
                      ps.color, ps.edge, ps.flags);
        o << b;
    }
    for (const auto& s : out) o << s << '\n';
    o << "</XPilotMap>\n";
    xml = o.str();
    return true;
}

} // namespace xpe
