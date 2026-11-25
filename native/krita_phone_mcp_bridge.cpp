// Krita Android Smartphone UI Mod + Embedded MCP Bridge (libdummytrivialinterface_arm64-v8a.so)
// Targets Krita 5.3.1.1 (arm64-v8a, Qt 5.15, Android)

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <map>
#include <memory>
#include <signal.h>
#include <sstream>
#include <string>
#include <vector>

#include <android/log.h>
#include <jni.h>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "KritaPhoneMCP", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "KritaPhoneMCP", __VA_ARGS__)

// ============================================================================
// Minimal Pure C++17 JSON Parser & Serializer (zero Qt ABI risk)
// ============================================================================
namespace json {

struct Value;
using Array = std::vector<Value>;
using Object = std::map<std::string, Value>;

struct Value {
    enum Type { Null, Bool, Number, String, ArrayT, ObjectT };
    Type type = Null;
    bool b = false;
    double n = 0.0;
    std::string s;
    Array a;
    Object o;

    Value() = default;
    Value(std::nullptr_t) : type(Null) {}
    Value(bool v) : type(Bool), b(v) {}
    Value(int v) : type(Number), n(static_cast<double>(v)) {}
    Value(double v) : type(Number), n(v) {}
    Value(const char *v) : type(String), s(v ? v : "") {}
    Value(std::string v) : type(String), s(std::move(v)) {}
    Value(Array v) : type(ArrayT), a(std::move(v)) {}
    Value(Object v) : type(ObjectT), o(std::move(v)) {}

    bool is_null() const { return type == Null; }
    bool is_bool() const { return type == Bool; }
    bool is_number() const { return type == Number; }
    bool is_string() const { return type == String; }
    bool is_array() const { return type == ArrayT; }
    bool is_object() const { return type == ObjectT; }

    std::string as_string(const std::string &def = "") const {
        return type == String ? s : def;
    }
    double as_double(double def = 0.0) const {
        return type == Number ? n : def;
    }
    int as_int(int def = 0) const {
        return type == Number ? static_cast<int>(n) : def;
    }
    bool as_bool(bool def = false) const {
        return type == Bool ? b : def;
    }
    const Value &get(const std::string &k) const {
        static const Value null_val;
        if (type != ObjectT) return null_val;
        auto it = o.find(k);
        return it == o.end() ? null_val : it->second;
    }
    bool has(const std::string &k) const {
        return type == ObjectT && o.find(k) != o.end();
    }
};

static void escape_str(const std::string &in, std::string &out) {
    out.push_back('"');
    for (unsigned char c : in) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    out.push_back('"');
}

static void dump_impl(const Value &v, std::string &out) {
    switch (v.type) {
        case Value::Null: out += "null"; break;
        case Value::Bool: out += (v.b ? "true" : "false"); break;
        case Value::Number: {
            if (std::isnan(v.n) || std::isinf(v.n)) {
                out += "null";
            } else if (v.n == std::floor(v.n) && std::fabs(v.n) < 1e15) {
                char buf[32];
                snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(v.n));
                out += buf;
            } else {
                char buf[64];
                snprintf(buf, sizeof(buf), "%.6g", v.n);
                out += buf;
            }
            break;
        }
        case Value::String: escape_str(v.s, out); break;
        case Value::ArrayT: {
            out.push_back('[');
            for (size_t i = 0; i < v.a.size(); ++i) {
                if (i) out.push_back(',');
                dump_impl(v.a[i], out);
            }
            out.push_back(']');
            break;
        }
        case Value::ObjectT: {
            out.push_back('{');
            bool first = true;
            for (const auto &kv : v.o) {
                if (!first) out.push_back(',');
                first = false;
                escape_str(kv.first, out);
                out.push_back(':');
                dump_impl(kv.second, out);
            }
            out.push_back('}');
            break;
        }
    }
}

inline std::string dump(const Value &v) {
    std::string out;
    dump_impl(v, out);
    return out;
}

class Parser {
    const std::string &src;
    size_t pos = 0;

    void skip_ws() {
        while (pos < src.size() && std::isspace(static_cast<unsigned char>(src[pos]))) ++pos;
    }

    bool parse_string(std::string &out) {
        if (pos >= src.size() || src[pos] != '"') return false;
        ++pos;
        while (pos < src.size()) {
            char c = src[pos++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos >= src.size()) return false;
                char e = src[pos++];
                switch (e) {
                    case '"': out.push_back('"'); break;
                    case '\\': out.push_back('\\'); break;
                    case '/': out.push_back('/'); break;
                    case 'b': out.push_back('\b'); break;
                    case 'f': out.push_back('\f'); break;
                    case 'n': out.push_back('\n'); break;
                    case 'r': out.push_back('\r'); break;
                    case 't': out.push_back('\t'); break;
                    case 'u': {
                        if (pos + 4 > src.size()) return false;
                        unsigned int cp = 0;
                        for (int i = 0; i < 4; ++i) {
                            char h = src[pos++];
                            cp <<= 4;
                            if (h >= '0' && h <= '9') cp |= (h - '0');
                            else if (h >= 'a' && h <= 'f') cp |= (h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') cp |= (h - 'A' + 10);
                            else return false;
                        }
                        if (cp < 0x80) {
                            out.push_back(static_cast<char>(cp));
                        } else if (cp < 0x800) {
                            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                        } else {
                            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                        }
                        break;
                    }
                    default: out.push_back(e); break;
                }
            } else {
                out.push_back(c);
            }
        }
        return false;
    }

public:
    explicit Parser(const std::string &s) : src(s) {}

    bool parse(Value &out) {
        skip_ws();
        if (pos >= src.size()) return false;
        char c = src[pos];
        if (c == 'n' && src.compare(pos, 4, "null") == 0) {
            pos += 4;
            out = Value(nullptr);
            return true;
        }
        if (c == 't' && src.compare(pos, 4, "true") == 0) {
            pos += 4;
            out = Value(true);
            return true;
        }
        if (c == 'f' && src.compare(pos, 5, "false") == 0) {
            pos += 5;
            out = Value(false);
            return true;
        }
        if (c == '"') {
            std::string s;
            if (!parse_string(s)) return false;
            out = Value(std::move(s));
            return true;
        }
        if (c == '[') {
            ++pos;
            Array arr;
            skip_ws();
            if (pos < src.size() && src[pos] == ']') {
                ++pos;
                out = Value(std::move(arr));
                return true;
            }
            while (pos < src.size()) {
                Value item;
                if (!parse(item)) return false;
                arr.push_back(std::move(item));
                skip_ws();
                if (pos < src.size() && src[pos] == ',') {
                    ++pos;
                    continue;
                }
                if (pos < src.size() && src[pos] == ']') {
                    ++pos;
                    out = Value(std::move(arr));
                    return true;
                }
                return false;
            }
            return false;
        }
        if (c == '{') {
            ++pos;
            Object obj;
            skip_ws();
            if (pos < src.size() && src[pos] == '}') {
                ++pos;
                out = Value(std::move(obj));
                return true;
            }
            while (pos < src.size()) {
                skip_ws();
                std::string key;
                if (!parse_string(key)) return false;
                skip_ws();
                if (pos >= src.size() || src[pos] != ':') return false;
                ++pos;
                Value val;
                if (!parse(val)) return false;
                obj[std::move(key)] = std::move(val);
                skip_ws();
                if (pos < src.size() && src[pos] == ',') {
                    ++pos;
                    continue;
                }
                if (pos < src.size() && src[pos] == '}') {
                    ++pos;
                    out = Value(std::move(obj));
                    return true;
                }
                return false;
            }
            return false;
        }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            char *endp = nullptr;
            double d = std::strtod(src.c_str() + pos, &endp);
            if (endp == src.c_str() + pos) return false;
            pos = static_cast<size_t>(endp - src.c_str());
            out = Value(d);
            return true;
        }
        return false;
    }
};

inline bool parse(const std::string &s, Value &out) {
    Parser p(s);
    return p.parse(out);
}

}  // namespace json

// ============================================================================
// Binary-Compatible Qt5 & libkis Minimal Declarations (ARM64 LP64 ABI)
// ============================================================================

namespace Qt {
enum CaseSensitivity { CaseInsensitive = 0, CaseSensitive = 1 };
enum Initialization { Uninitialized };
enum AspectRatioMode { IgnoreAspectRatio = 0, KeepAspectRatio = 1, KeepAspectRatioByExpanding = 2 };
enum TransformationMode { FastTransformation = 0, SmoothTransformation = 1 };
enum GlobalColor { color0, color1, black, white, darkGray, gray, lightGray, red, green, blue, cyan, magenta, yellow, darkRed, darkGreen, darkBlue, darkCyan, darkMagenta, darkYellow, transparent };
enum PenStyle { NoPen = 0, SolidLine = 1, DashLine = 2, DotLine = 3, DashDotLine = 4, DashDotDotLine = 5 };
enum PenCapStyle { FlatCap = 0x00, SquareCap = 0x10, RoundCap = 0x20 };
enum PenJoinStyle { MiterJoin = 0x00, BevelJoin = 0x40, RoundJoin = 0x80 };
enum BrushStyle { NoBrush = 0, SolidPattern = 1 };
enum FillRule { OddEvenFill = 0, WindingFill = 1 };
enum AlignmentFlag { AlignLeft = 0x0001, AlignRight = 0x0002, AlignHCenter = 0x0004, AlignTop = 0x0020, AlignBottom = 0x0040, AlignVCenter = 0x0080, AlignCenter = 0x0084 };
enum TextFlag { TextWordWrap = 0x1000 };
enum TimerType { PreciseTimer = 0, CoarseTimer = 1, VeryCoarseTimer = 2 };
enum FindChildOption { FindDirectChildrenOnly = 0x0, FindChildrenRecursively = 0x1 };
enum ToolBarArea { LeftToolBarArea = 0x1, RightToolBarArea = 0x2, TopToolBarArea = 0x4, BottomToolBarArea = 0x8, AllToolBarAreas = 0xf };
enum DockWidgetArea { LeftDockWidgetArea = 0x1, RightDockWidgetArea = 0x2, TopDockWidgetArea = 0x4, BottomDockWidgetArea = 0x8, AllDockWidgetAreas = 0xf };
enum Orientation { Horizontal = 0x1, Vertical = 0x2 };
enum ImageConversionFlag { AutoColor = 0x00000000 };
enum SizeMode { AbsoluteSize = 0, RelativeSize = 1 };
enum ApplicationState { ApplicationSuspended = 0, ApplicationHidden = 1, ApplicationInactive = 2, ApplicationActive = 4 };
}  // namespace Qt

template <typename Enum>
struct QFlags {
    int i;
    QFlags() : i(0) {}
    QFlags(Enum e) : i(static_cast<int>(e)) {}
    QFlags(int v) : i(v) {}
};

struct QArrayData {
    int ref;
    int size;
    uint32_t alloc : 31;
    uint32_t capacityReserved : 1;
    ptrdiff_t offset;
    static void deallocate(QArrayData *data, size_t objectSize, size_t alignment);
    static QArrayData shared_null[2];
};

struct QByteArray {
    QArrayData *d;
    QByteArray() : d(QArrayData::shared_null) {}
    QByteArray(const char *data, int size = -1);
    QByteArray(const QByteArray &o) : d(o.d) {
        if (d->ref > 0) __atomic_add_fetch(&d->ref, 1, __ATOMIC_RELAXED);
    }
    ~QByteArray() {
        if (d->ref >= 0 && __atomic_sub_fetch(&d->ref, 1, __ATOMIC_ACQ_REL) == 0) {
            QArrayData::deallocate(d, 1, 8);
        }
    }
    QByteArray &operator=(const QByteArray &o) {
        if (this != &o) {
            if (o.d->ref > 0) __atomic_add_fetch(&o.d->ref, 1, __ATOMIC_RELAXED);
            if (d->ref >= 0 && __atomic_sub_fetch(&d->ref, 1, __ATOMIC_ACQ_REL) == 0) {
                QArrayData::deallocate(d, 1, 8);
            }
            d = o.d;
        }
        return *this;
    }
    const char *constData() const {
        return reinterpret_cast<const char *>(d) + d->offset;
    }
    int size() const { return d->size; }
    QByteArray toBase64() const;
    static QByteArray fromBase64(const QByteArray &base64);
};

struct QString {
    QArrayData *d;
    static QString fromUtf8_helper(const char *str, int size);
    QByteArray toUtf8() const;

    QString() : d(QArrayData::shared_null) {}
    QString(const char *utf8) {
        if (utf8) {
            QString tmp = fromUtf8_helper(utf8, static_cast<int>(std::strlen(utf8)));
            d = tmp.d;
            tmp.d = QArrayData::shared_null;
        } else {
            d = QArrayData::shared_null;
        }
    }
    QString(const std::string &s) {
        QString tmp = fromUtf8_helper(s.data(), static_cast<int>(s.size()));
        d = tmp.d;
        tmp.d = QArrayData::shared_null;
    }
    QString(const QString &o) : d(o.d) {
        if (d->ref > 0) __atomic_add_fetch(&d->ref, 1, __ATOMIC_RELAXED);
    }
    ~QString() {
        if (d->ref >= 0 && __atomic_sub_fetch(&d->ref, 1, __ATOMIC_ACQ_REL) == 0) {
            QArrayData::deallocate(d, 2, 8);
        }
    }
    QString &operator=(const QString &o) {
        if (this != &o) {
            if (o.d->ref > 0) __atomic_add_fetch(&o.d->ref, 1, __ATOMIC_RELAXED);
            if (d->ref >= 0 && __atomic_sub_fetch(&d->ref, 1, __ATOMIC_ACQ_REL) == 0) {
                QArrayData::deallocate(d, 2, 8);
            }
            d = o.d;
        }
        return *this;
    }
    std::string toStd() const {
        QByteArray ba = toUtf8();
        return std::string(ba.constData(), static_cast<size_t>(ba.size()));
    }
};

struct QListData {
    struct Data {
        int ref;
        int alloc;
        int begin;
        int end;
        void *array[1];
    };
    static Data shared_null;
    static void dispose(Data *d);
    void **append();
};

template <typename T>
struct QList {
    QListData::Data *d;
    QList() : d(&QListData::shared_null) {}
    QList(const QList &o) : d(o.d) {
        if (d->ref > 0) __atomic_add_fetch(&d->ref, 1, __ATOMIC_RELAXED);
    }
    ~QList() {
        if (d->ref >= 0 && __atomic_sub_fetch(&d->ref, 1, __ATOMIC_ACQ_REL) == 0) {
            if constexpr (sizeof(T) > sizeof(void *)) {
                for (int i = d->begin; i < d->end; ++i) {
                    delete reinterpret_cast<T *>(d->array[i]);
                }
            }
            QListData::dispose(d);
        }
    }
    int size() const { return d->end - d->begin; }
    bool isEmpty() const { return d->end == d->begin; }
    void *raw_at(int i) const { return d->array[d->begin + i]; }
    T at(int i) const {
        return reinterpret_cast<T>(d->array[d->begin + i]);
    }
    void append(const T &t) {
        QListData *ld = reinterpret_cast<QListData *>(this);
        void **slot = ld->append();
        if constexpr (sizeof(T) > sizeof(void *)) {
            *slot = new T(t);
        } else {
            std::memcpy(slot, &t, sizeof(T));
        }
    }
};

struct QPoint {
    int xp, yp;
    QPoint() : xp(0), yp(0) {}
    QPoint(int x, int y) : xp(x), yp(y) {}
};

struct QPointF {
    double xp, yp;
    QPointF() : xp(0.0), yp(0.0) {}
    QPointF(double x, double y) : xp(x), yp(y) {}
};

struct QSize {
    int wd, ht;
    QSize() : wd(-1), ht(-1) {}
    QSize(int w, int h) : wd(w), ht(h) {}
};

struct QRect {
    int x1, y1, x2, y2;
    QRect() : x1(0), y1(0), x2(-1), y2(-1) {}
    QRect(int x, int y, int w, int h) : x1(x), y1(y), x2(x + w - 1), y2(y + h - 1) {}
    int x() const { return x1; }
    int y() const { return y1; }
    int width() const { return x2 - x1 + 1; }
    int height() const { return y2 - y1 + 1; }
};

struct QRectF {
    double xp, yp, w, h;
    QRectF() : xp(0), yp(0), w(0), h(0) {}
    QRectF(double x, double y, double width, double height) : xp(x), yp(y), w(width), h(height) {}
};

struct QColor {
    int cspec;
    union {
        struct {
            uint16_t alpha;
            uint16_t red;
            uint16_t green;
            uint16_t blue;
            uint16_t pad;
        } argb;
        uint16_t array[5];
    } ct;
    QColor() : cspec(0) { std::memset(&ct, 0, sizeof(ct)); }
    QColor(const QColor &o) : cspec(o.cspec) { std::memcpy(&ct, &o.ct, sizeof(ct)); }
    QColor &operator=(const QColor &o);
    QColor(Qt::GlobalColor c);
    QColor(uint32_t rgb);
    void setNamedColor(const QString &name);
    QString name() const;
    int red() const;
    int green() const;
    int blue() const;
    int alpha() const;
};

static QColor parseColor(const std::string &s, const QColor &fallback = QColor(Qt::black)) {
    if (s.empty()) return fallback;
    QColor c;
    c.setNamedColor(QString(s));
    return c;
}

struct QVariant {
    struct Private {
        union Data {
            char c;
            int i;
            uint32_t u;
            bool b;
            double d;
            void *ptr;
        } data;
        uint32_t type : 30;
        uint32_t is_shared : 1;
        uint32_t is_null : 1;
    } d;
    QVariant() { d.type = 0; d.is_shared = 0; d.is_null = 1; d.data.ptr = nullptr; }
    QVariant(const QVariant &);
    QVariant &operator=(const QVariant &);
    QVariant(bool v);
    QVariant(int v);
    QVariant(double v);
    QVariant(const QString &v);
    ~QVariant();
    QString toString() const;
    int toInt(bool *ok = nullptr) const;
    double toDouble(bool *ok = nullptr) const;
    bool toBool() const;
};

struct QMetaMethod;
struct QChildEvent;
struct QTimerEvent;

struct QMetaObject {
    struct {
        const QMetaObject *superdata;
        const void *stringdata;
        const uint32_t *data;
        const void *static_metacall;
        const void *relatedMetaObjects;
        const void *extradata;
    } d;
    enum Call { InvokeMetaMethod, ReadProperty, WriteProperty, ResetProperty, QueryPropertyDesignable, QueryPropertyScriptable, QueryPropertyStored, QueryPropertyEditable, QueryPropertyUser, CreateInstance, IndexOfMethod, RegisterPropertyMetaType, RegisterMethodArgumentMetaType };
    const char *className() const;
    bool inherits(const QMetaObject *metaObject) const;
};

struct QObjectData {
    void *vptr;
    void *q_ptr;
    void *parent;
    QList<void *> children;
    uint32_t isWidget : 1;
    uint32_t blockSig : 1;
    uint32_t wasDeleted : 1;
    uint32_t isDeletingChildren : 1;
    uint32_t sendChildEvents : 1;
    uint32_t receiveChildEvents : 1;
    uint32_t isWindow : 1;
    uint32_t deleteLaterCalled : 1;
    uint32_t unused : 24;
    int postedEvents;
    QMetaObject *metaObject;
    QMetaObject *dynamicMetaObject() const;
};

struct QEvent {
    void *d;
    uint16_t t;
    uint16_t flags;
    enum Type {
        Timer = 1,
        MouseButtonRelease = 3,
        Resize = 14,
        Show = 17,
        ApplicationStateChange = 214,
        User = 1000
    };
    explicit QEvent(Type type);
    virtual ~QEvent();
};
static_assert(offsetof(QEvent, t) == 16, "QEvent::t must be at offset 16");
static_assert(sizeof(QEvent) == 24, "sizeof(QEvent) must be 24");

struct QTimerEvent : public QEvent {
    int id;
    int timerId() const { return id; }
};

struct QObject {
    QObjectData *d_ptr;
    explicit QObject(QObject *parent = nullptr);
    virtual const QMetaObject *metaObject() const;
    virtual void *qt_metacast(const char *);
    virtual int qt_metacall(QMetaObject::Call, int, void **);
    virtual ~QObject();
    virtual bool event(QEvent *);
    virtual bool eventFilter(QObject *, QEvent *);
    virtual void timerEvent(QTimerEvent *);
    virtual void childEvent(QChildEvent *);
    virtual void customEvent(QEvent *);
    virtual void connectNotify(const QMetaMethod &);
    virtual void disconnectNotify(const QMetaMethod &);

    static QMetaObject staticMetaObject;
    void installEventFilter(QObject *filterObj);
    int startTimer(int interval, Qt::TimerType timerType = Qt::CoarseTimer);
    void killTimer(int id);
    void moveToThread(struct QThread *targetThread);
    QThread *thread() const;
    QString objectName() const;
    void setObjectName(const QString &name);
    void deleteLater();
    bool inherits(const char *classname) const {
        const QMetaObject *mo = metaObject();
        while (mo) {
            if (std::strcmp(mo->className(), classname) == 0) return true;
            mo = mo->d.superdata;
        }
        return false;
    }
};

void qt_qFindChildren_helper(const QObject *parent, const QString &name, const QMetaObject &mo, QList<void *> *list, QFlags<Qt::FindChildOption> options);

struct QCoreApplication : public QObject {
    static QCoreApplication *instance() { return self; }
    static QCoreApplication *self;
    static void postEvent(QObject *receiver, QEvent *event, int priority = 0);
};

struct QScreen : public QObject {
    QRect geometry() const;
    QRect availableGeometry() const;
};

struct QGuiApplication : public QCoreApplication {
    static QScreen *primaryScreen();
    static Qt::ApplicationState applicationState();
};

struct QHighDpiScaling {
    static void setScreenFactor(QScreen *screen, double factor);
    static void setGlobalFactor(double factor);
};

struct QIcon {
    void *d;
    QIcon();
    ~QIcon();
};

struct QTransform {
    double affine[3][3];
    uint32_t m_dirty;
    QTransform();
};

struct QPaintDevice {
    void *vptr_paintdevice;
    uint16_t painters;
    void *reserved;
};
static_assert(sizeof(QPaintDevice) == 24, "sizeof(QPaintDevice) must be 24");

struct QImage : public QPaintDevice {
    void *d;
    enum Format { Format_Invalid = 0, Format_ARGB32 = 5, Format_ARGB32_Premultiplied = 6 };
    QImage();
    QImage(const QImage &);
    QImage &operator=(const QImage &);
    QImage(int width, int height, Format format);
    QImage(uint8_t *data, int width, int height, int bytesPerLine, Format format, void (*cleanupFunction)(void *) = nullptr, void *cleanupInfo = nullptr);
    ~QImage();
    uint8_t *bits();
    bool save(const QString &fileName, const char *format = nullptr, int quality = -1) const;
    bool save(struct QIODevice *device, const char *format = nullptr, int quality = -1) const;
    bool loadFromData(const uint8_t *buf, int len, const char *format = nullptr);
    QImage scaled(const QSize &s, Qt::AspectRatioMode aspectMode = Qt::IgnoreAspectRatio, Qt::TransformationMode mode = Qt::FastTransformation) const;
};
static_assert(sizeof(QImage) == 32, "sizeof(QImage) must be 32");

struct QPixmap : public QPaintDevice {
    void *data;
    QPixmap(const QPixmap &);
    QPixmap &operator=(const QPixmap &);
    ~QPixmap();
    QImage toImage() const;
    bool save(const QString &fileName, const char *format = nullptr, int quality = -1) const;
};
static_assert(sizeof(QPixmap) == 32, "sizeof(QPixmap) must be 32");

struct QIODevice : public QObject {
    enum OpenModeFlag { NotOpen = 0x0000, ReadOnly = 0x0001, WriteOnly = 0x0002, ReadWrite = 0x0003 };
};

struct QBuffer : public QIODevice {
    uint64_t _buf_pad[4];
    QBuffer(QByteArray *buf, QObject *parent = nullptr);
    ~QBuffer();
    bool open(QFlags<QIODevice::OpenModeFlag> openMode);
    void close();
};

struct QPen {
    void *d;
    QPen();
    QPen(const QPen &);
    QPen &operator=(const QPen &);
    QPen(Qt::PenStyle style);
    QPen(const QColor &color);
    ~QPen();
    void setColor(const QColor &color);
    void setWidthF(double width);
    void setStyle(Qt::PenStyle style);
    void setCapStyle(Qt::PenCapStyle pcs);
    void setJoinStyle(Qt::PenJoinStyle pcs);
};

struct QGradient {
    int m_type;
    int m_spread;
    void *m_stops; // QVector<QPair<double, QColor>> - use setColorAt
    double m_data[16];
    int m_coordinateMode;
    void setColorAt(double pos, const QColor &color);
};

struct QLinearGradient : public QGradient {
    QLinearGradient(const QPointF &start, const QPointF &finalStop);
    ~QLinearGradient();
};

struct QRadialGradient : public QGradient {
    QRadialGradient(const QPointF &center, double radius);
    ~QRadialGradient();
};

struct QBrush {
    void *d;
    QBrush();
    QBrush(const QBrush &);
    QBrush &operator=(const QBrush &);
    QBrush(Qt::BrushStyle bs);
    QBrush(const QColor &color, Qt::BrushStyle bs = Qt::SolidPattern);
    QBrush(const QGradient &gradient);
    ~QBrush();
};

struct QFont {
    void *d;
    int resolve_mask;
    QFont();
    QFont(const QFont &);
    QFont &operator=(const QFont &);
    QFont(const QString &family, int pointSize = -1, int weight = -1, bool italic = false);
    ~QFont();
    void setWeight(int);
    void setItalic(bool);
    void setPixelSize(int);
};

struct QPainterPath {
    void *d;
    QPainterPath();
    ~QPainterPath();
    void moveTo(const QPointF &p);
    void lineTo(const QPointF &p);
    void cubicTo(const QPointF &ctrlPt1, const QPointF &ctrlPt2, const QPointF &endPt);
    void quadTo(const QPointF &ctrlPt, const QPointF &endPt);
    void closeSubpath();
    void setFillRule(Qt::FillRule fillRule);
};

struct QPainter {
    void *d;
    enum RenderHint { Antialiasing = 0x01, TextAntialiasing = 0x02, SmoothPixmapTransform = 0x04 };
    enum CompositionMode {
        CompositionMode_SourceOver = 0,
        CompositionMode_DestinationOver = 1,
        CompositionMode_Clear = 2,
        CompositionMode_Source = 3,
        CompositionMode_Plus = 12,
        CompositionMode_Multiply = 13,
        CompositionMode_Screen = 14,
        CompositionMode_Overlay = 15,
        CompositionMode_Darken = 16,
        CompositionMode_Lighten = 17,
        CompositionMode_HardLight = 20,
        CompositionMode_SoftLight = 21,
        CompositionMode_Difference = 22
    };
    QPainter();
    ~QPainter();
    bool begin(QPaintDevice *paintDevice);
    bool end();
    void setRenderHint(RenderHint hint, bool on = true);
    void setCompositionMode(CompositionMode mode);
    void setPen(const QPen &pen);
    void setPen(Qt::PenStyle style);
    void setBrush(const QBrush &brush);
    void setBrush(Qt::BrushStyle style);
    void setFont(const QFont &font);
    void setOpacity(double opacity);
    void fillRect(const QRectF &r, const QColor &color);
    void fillRect(const QRectF &r, const QBrush &brush);
    void drawLines(const QPointF *pointPairs, int lineCount);
    void drawRects(const QRectF *rects, int rectCount);
    void drawRoundedRect(const QRectF &rect, double xRadius, double yRadius, Qt::SizeMode mode = static_cast<Qt::SizeMode>(0));
    void drawEllipse(const QRectF &r);
    void drawPolygon(const QPointF *points, int pointCount, Qt::FillRule fillRule = Qt::OddEvenFill);
    void drawPolyline(const QPointF *points, int pointCount);
    void drawPath(const QPainterPath &path);
    void drawText(const QRectF &r, int flags, const QString &text, QRectF *br = nullptr);
    void drawImage(const QRectF &targetRect, const QImage &image, const QRectF &sourceRect, QFlags<Qt::ImageConversionFlag> flags = Qt::AutoColor);
};

struct QWidget : public QObject, public QPaintDevice {
    void *data;
    uint64_t _pad[4];
    static QMetaObject staticMetaObject;
    void show();
    void hide();
    void setVisible(bool visible);
    void resize(const QSize &s);
    void setGeometry(const QRect &r);
    QRect frameGeometry() const;
    QPixmap grab(const QRect &rectangle = QRect(0, 0, -1, -1));
    void setStyleSheet(const QString &styleSheet);
};

struct QAction : public QObject {
    enum ActionEvent { Trigger = 0, Hover = 1 };
    void activate(ActionEvent event);
    QString text() const;
    bool isChecked() const;
    void setChecked(bool);
};

struct QDockWidget : public QWidget {
    static QMetaObject staticMetaObject;
    void setFloating(bool floating);
    void setAllowedAreas(QFlags<Qt::DockWidgetArea> areas);
};

struct QToolBar : public QWidget {
    static QMetaObject staticMetaObject;
    explicit QToolBar(const QString &title, QWidget *parent = nullptr);
    void setMovable(bool movable);
    void setIconSize(const QSize &iconSize);
    QAction *addWidget(QWidget *widget);
};

struct QAbstractButton : public QWidget {
    void setText(const QString &text);
};

struct QToolButton : public QAbstractButton {
    explicit QToolButton(QWidget *parent = nullptr);
};

struct QMainWindow : public QWidget {
    static QMetaObject staticMetaObject;
    void setIconSize(const QSize &iconSize);
    void addToolBar(Qt::ToolBarArea area, QToolBar *toolbar);
    void addDockWidget(Qt::DockWidgetArea area, QDockWidget *dockwidget);
    void tabifyDockWidget(QDockWidget *first, QDockWidget *second);
    Qt::DockWidgetArea dockWidgetArea(QDockWidget *dockwidget) const;
};

struct KisMainWindow : public QMainWindow {};

struct KisDocument : public QObject {};

struct KisPart : public QObject {
    static bool exists();
    static KisPart *instance();
    KisMainWindow *currentMainwindow() const;
    int documentCount() const;
    int viewCount(KisDocument *doc) const;
};

struct QJSValue {
    uint64_t val[2];
    QJSValue(const QJSValue &);
    QJSValue &operator=(const QJSValue &);
    ~QJSValue();
    bool isUndefined() const;
    bool isNull() const;
    bool isError() const;
    QString toString() const;
    double toNumber() const;
    bool toBool() const;
    void setProperty(const QString &name, const QJSValue &value);
};

struct QJSEngine : public QObject {
    void *m_v4Engine;
    uint64_t _js_pad[4];
    QJSEngine();
    ~QJSEngine();
    QJSValue globalObject() const;
    QJSValue newQObject(QObject *object);
    QJSValue evaluate(const QString &program, const QString &fileName = QString(), int lineNumber = 1);
};

struct QQmlEngine : public QJSEngine {
    enum ObjectOwnership { CppOwnership = 0, JavaScriptOwnership = 1 };
    static void setObjectOwnership(QObject *object, ObjectOwnership ownership);
};

// Note: QJSValue::setProperty is needed to bind globals into QJSEngine::globalObject()
// Let's check or declare QJSValue::setProperty(QString const&, QJSValue const&)
// Wait: let's verify QJSValue::setProperty exists in libQt5Qml_arm64-v8a.so!

// ============================================================================
// libkis (Krita Scripting API) Declarations
// ============================================================================
struct InfoObject : public QObject {
    InfoObject(QObject *parent = nullptr);
    void setProperty(const QString &key, QVariant value);
    QVariant property(const QString &key);
};

struct ManagedColor : public QObject {
    ManagedColor(QObject *parent = nullptr);
    ManagedColor(const QString &colorModel, const QString &colorDepth, const QString &colorProfile, QObject *parent = nullptr);
    static ManagedColor *fromQColor(const QColor &qcolor, struct Canvas *canvas = nullptr);
    QString toQString();
};

struct Resource : public QObject {
    QString name() const;
    QString type() const;
};

struct Filter : public QObject {
    Filter();
    QString name() const;
    void setName(const QString &name);
    InfoObject *configuration() const;
    void setConfiguration(InfoObject *value);
    bool apply(struct Node *node, int x, int y, int width, int height);
};

struct Selection : public QObject {
    Selection(QObject *parent = nullptr);
    int x() const;
    int y() const;
    int width() const;
    int height() const;
    void select(int x, int y, int width, int height, int value);
    void selectAll(Node *node, int value);
    void clear();
    void invert();
    void feather(int radius);
    void grow(int xradius, int yradius);
    void shrink(int xradius, int yradius, bool edgeLock);
    void border(int xradius, int yradius);
    void smooth();
    void cut(Node *node);
    void copy(Node *node);
    void paste(Node *node, int x, int y);
};

struct Node : public QObject {
    QString name() const;
    void setName(QString name);
    QString type() const;
    bool visible() const;
    void setVisible(bool visible);
    int opacity() const;
    void setOpacity(int value);
    QString blendingMode() const;
    void setBlendingMode(QString value);
    bool locked() const;
    void setLocked(bool value);
    bool alphaLocked() const;
    void setAlphaLocked(bool value);
    bool inheritAlpha() const;
    void setInheritAlpha(bool value);
    int colorLabel() const;
    void setColorLabel(int index);
    QString colorModel() const;
    QString colorDepth() const;
    QString colorProfile() const;
    QRect bounds() const;
    QPoint position() const;
    void move(int x, int y);
    QList<Node *> childNodes() const;
    Node *parentNode() const;
    bool addChildNode(Node *child, Node *above);
    bool removeChildNode(Node *child);
    bool remove();
    Node *duplicate();
    Node *mergeDown();
    QByteArray pixelData(int x, int y, int w, int h) const;
    bool setPixelData(QByteArray value, int x, int y, int w, int h);
    void paintLine(QPointF pointOne, QPointF pointTwo, double pressureOne, double pressureTwo, QString strokeStyle);
    void paintRectangle(const QRectF &rect, QString strokeStyle, QString fillStyle);
    void paintEllipse(const QRectF &rect, QString strokeStyle, QString fillStyle);
    void paintPolygon(QList<QPointF> list, QString strokeStyle, QString fillStyle);
    void paintPath(const QPainterPath &path, QString strokeStyle, QString fillStyle);
};

struct VectorLayer : public Node {
    QList<struct Shape *> addShapesFromSvg(const QString &svg);
    QString toSvg();
};

struct Document : public QObject {
    QString name() const;
    void setName(QString value);
    QString fileName() const;
    void setFileName(QString value);
    int width() const;
    int height() const;
    int resolution() const;
    QString colorModel() const;
    QString colorDepth() const;
    QString colorProfile() const;
    bool modified() const;
    QRect bounds() const;
    QColor backgroundColor();
    bool setBackgroundColor(const QColor &color);
    Node *rootNode() const;
    QList<Node *> topLevelNodes() const;
    Node *activeNode() const;
    void setActiveNode(Node *value);
    Node *nodeByName(const QString &name) const;
    Node *createNode(const QString &name, const QString &nodeType);
    Node *createGroupLayer(const QString &name);
    VectorLayer *createVectorLayer(const QString &name);
    Selection *selection() const;
    void setSelection(Selection *value);
    void refreshProjection();
    void waitForDone();
    bool save();
    bool saveAs(const QString &filename);
    bool exportImage(const QString &filename, const InfoObject &exportConfiguration);
    QImage projection(int x = 0, int y = 0, int w = 0, int h = 0) const;
    QImage thumbnail(int w, int h) const;
    bool resizeImage(int x, int y, int w, int h);
    bool scaleImage(int w, int h, int xres, int yres, QString strategy);
    bool crop(int x, int y, int w, int h);
    bool flatten();
    bool close();
    void setModified(bool value);
    void setOwnsDocument(bool ownsDocument);
    void setBatchmode(bool value);
    bool batchmode() const;
};

struct Canvas : public QObject {
    double zoomLevel() const;
    void setZoomLevel(double value);
    void resetZoom();
    double rotation() const;
    void setRotation(double angle);
    void resetRotation();
    bool mirror() const;
    void setMirror(bool value);
    bool wrapAroundMode() const;
    void setWrapAroundMode(bool value);
    void pan(const QPoint &offset);
};

struct View : public QObject {
    Document *document() const;
    Canvas *canvas() const;
    ManagedColor *foregroundColor() const;
    void setForeGroundColor(ManagedColor *color);
    ManagedColor *backgroundColor() const;
    void setBackGroundColor(ManagedColor *color);
    Resource *currentBrushPreset() const;
    void setCurrentBrushPreset(Resource *resource);
    QString currentBlendingMode() const;
    void setCurrentBlendingMode(const QString &blendingMode);
    double brushSize() const;
    void setBrushSize(double brushSize);
    double brushRotation() const;
    void setBrushRotation(double brushRotation);
    double paintingOpacity() const;
    void setPaintingOpacity(double opacity);
    double paintingFlow() const;
    void setPaintingFlow(double flow);
    bool eraserMode() const;
    void setEraserMode(bool value);
    void showFloatingMessage(const QString &message, const QIcon &icon, int timeout, int priority);
};

struct Window : public QObject {
    QMainWindow *qwindow() const;
    QList<QDockWidget *> dockers() const;
    View *activeView() const;
    View *addView(Document *document);
    void activate();
};

struct Krita : public QObject {
    static Krita *instance();
    QString version() const;
    Window *activeWindow() const;
    Document *activeDocument() const;
    void setActiveDocument(Document *value);
    QList<Document *> documents() const;
    Document *createDocument(int width, int height, const QString &name, const QString &colorModel, const QString &colorDepth, const QString &profile, double resolution);
    Document *openDocument(const QString &filename);
    QAction *action(const QString &name) const;
    QList<QAction *> actions() const;
    Filter *filter(const QString &name) const;
    QList<QString> filters() const;
    QList<QString> profiles(const QString &colorModel, const QString &colorDepth) const;
    void setBatchmode(bool value);
    bool batchmode() const;
    QList<Resource *> resources(QString &type) const; // Note: actually returns QMap<QString, Resource*> in C++! We won't call resources() directly unless needed.
};

// ============================================================================
// Original DummyTrivialInterface Symbol Preservation
// ============================================================================
class DummyTrivialInterface : public QObject {
public:
    static QMetaObject staticMetaObject;
    const QMetaObject *metaObject() const override { return &staticMetaObject; }
    void *qt_metacast(const char *clname) override {
        if (!clname) return nullptr;
        if (std::strcmp(clname, "DummyTrivialInterface") == 0) return static_cast<void *>(this);
        return QObject::qt_metacast(clname);
    }
    int qt_metacall(QMetaObject::Call c, int id, void **a) override {
        return QObject::qt_metacall(c, id, a);
    }
    ~DummyTrivialInterface() override = default;
};

QMetaObject DummyTrivialInterface::staticMetaObject = {
    {&QObject::staticMetaObject, nullptr, nullptr, nullptr, nullptr, nullptr}
};

// ============================================================================
// Bridge State & Synchronization (Heap-Refcounted Requests, Zero Use-After-Free)
// ============================================================================
struct McpRequest {
    std::string req_json;
    std::string resp_json;
    bool done = false;
    std::atomic<bool> cancelled{false};
    int timeout_ms = 45000;
    pthread_mutex_t mu;
    pthread_cond_t cv;

    McpRequest() {
        pthread_mutex_init(&mu, nullptr);
        pthread_condattr_t attr;
        pthread_condattr_init(&attr);
        pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
        pthread_cond_init(&cv, &attr);
        pthread_condattr_destroy(&attr);
    }

    ~McpRequest() {
        pthread_cond_destroy(&cv);
        pthread_mutex_destroy(&mu);
    }
};

struct McpEvent : public QEvent {
    std::shared_ptr<McpRequest> req;
    explicit McpEvent(std::shared_ptr<McpRequest> r)
        : QEvent(static_cast<QEvent::Type>(QEvent::User + 101)), req(std::move(r)) {}
};

static const QEvent::Type kInitEventType = static_cast<QEvent::Type>(QEvent::User + 100);
static const QEvent::Type kMcpEventType = static_cast<QEvent::Type>(QEvent::User + 101);
static const QEvent::Type kDrainQueueEventType = static_cast<QEvent::Type>(QEvent::User + 102);
static double g_phone_scale = 1.55;
static std::atomic<bool> g_fgs_active{false};
static std::atomic<bool> g_ui_ready{false};
static std::atomic<int> g_in_flight_requests{0};
static std::atomic<uint64_t> g_total_requests{0};
static std::atomic<int64_t> g_last_wakelock_ms{0};

static int64_t monotonic_ms() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<int64_t>(ts.tv_sec) * 1000LL + static_cast<int64_t>(ts.tv_nsec) / 1000000LL;
}

namespace QtAndroidPrivate {
jobject activity();
jobject context();
JavaVM *javaVM();
}

static bool set_android_foreground_service(bool enable, int port = 9876) {
    JavaVM *vm = QtAndroidPrivate::javaVM();
    jobject ctx = QtAndroidPrivate::activity();
    if (!ctx) ctx = QtAndroidPrivate::context();
    if (!vm || !ctx) {
        LOGE("set_android_foreground_service: vm=%p ctx=%p", vm, ctx);
        return false;
    }

    JNIEnv *env = nullptr;
    bool attached = false;
    jint get_rc = vm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6);
    if (get_rc == JNI_EDETACHED) {
        if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK) {
            LOGE("AttachCurrentThread failed");
            return false;
        }
        attached = true;
    } else if (get_rc != JNI_OK || !env) {
        LOGE("GetEnv failed: %d", get_rc);
        return false;
    }

    bool ok = false;
    jclass ctxCls = nullptr;
    jobject loader = nullptr;
    jclass loaderCls = nullptr;
    jstring clsName = nullptr;
    jclass fgsCls = nullptr;
    jclass contextCls = nullptr;

    ctxCls = env->GetObjectClass(ctx);
    if (ctxCls) {
        jmethodID getCl = env->GetMethodID(ctxCls, "getClassLoader", "()Ljava/lang/ClassLoader;");
        if (getCl) loader = env->CallObjectMethod(ctx, getCl);
    }
    if (env->ExceptionCheck()) { env->ExceptionDescribe(); env->ExceptionClear(); goto cleanup; }

    if (loader) {
        loaderCls = env->GetObjectClass(loader);
        jmethodID loadCls = loaderCls ? env->GetMethodID(loaderCls, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;") : nullptr;
        clsName = env->NewStringUTF("org.krita.android.McpForegroundService");
        if (loadCls && clsName) {
            fgsCls = static_cast<jclass>(env->CallObjectMethod(loader, loadCls, clsName));
        }
    }
    if (env->ExceptionCheck()) { env->ExceptionDescribe(); env->ExceptionClear(); goto cleanup; }

    contextCls = env->FindClass("android/content/Context");
    if (fgsCls && contextCls) {
        if (enable) {
            jmethodID m = env->GetStaticMethodID(fgsCls, "ensureStarted", "(Landroid/content/Context;I)V");
            if (m) {
                env->CallStaticVoidMethod(fgsCls, m, ctx, static_cast<jint>(port));
                if (!env->ExceptionCheck()) {
                    g_fgs_active = true;
                    ok = true;
                    LOGI("McpForegroundService ensureStarted invoked (port=%d)", port);
                } else {
                    env->ExceptionDescribe();
                    env->ExceptionClear();
                }
            }
        } else {
            jmethodID m = env->GetStaticMethodID(fgsCls, "requestStop", "(Landroid/content/Context;)V");
            if (m) {
                env->CallStaticVoidMethod(fgsCls, m, ctx);
                if (!env->ExceptionCheck()) {
                    g_fgs_active = false;
                    ok = true;
                    LOGI("McpForegroundService requestStop invoked");
                } else {
                    env->ExceptionDescribe();
                    env->ExceptionClear();
                }
            }
        }
    }

cleanup:
    if (contextCls) env->DeleteLocalRef(contextCls);
    if (fgsCls) env->DeleteLocalRef(fgsCls);
    if (clsName) env->DeleteLocalRef(clsName);
    if (loaderCls) env->DeleteLocalRef(loaderCls);
    if (loader) env->DeleteLocalRef(loader);
    if (ctxCls) env->DeleteLocalRef(ctxCls);
    if (attached) vm->DetachCurrentThread();
    return ok;
}

static bool is_android_foreground_service_running() {
    JavaVM *vm = QtAndroidPrivate::javaVM();
    jobject ctx = QtAndroidPrivate::activity();
    if (!ctx) ctx = QtAndroidPrivate::context();
    if (!vm || !ctx) return g_fgs_active.load();

    JNIEnv *env = nullptr;
    bool attached = false;
    jint get_rc = vm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6);
    if (get_rc == JNI_EDETACHED) {
        if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK) return g_fgs_active.load();
        attached = true;
    } else if (get_rc != JNI_OK || !env) {
        return g_fgs_active.load();
    }

    bool running = g_fgs_active.load();
    jclass ctxCls = env->GetObjectClass(ctx);
    jobject loader = nullptr;
    jclass loaderCls = nullptr;
    jstring clsName = nullptr;
    jclass fgsCls = nullptr;

    if (ctxCls) {
        jmethodID getCl = env->GetMethodID(ctxCls, "getClassLoader", "()Ljava/lang/ClassLoader;");
        if (getCl) loader = env->CallObjectMethod(ctx, getCl);
    }
    if (env->ExceptionCheck()) { env->ExceptionClear(); goto done; }
    if (loader) {
        loaderCls = env->GetObjectClass(loader);
        jmethodID loadCls = loaderCls ? env->GetMethodID(loaderCls, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;") : nullptr;
        clsName = env->NewStringUTF("org.krita.android.McpForegroundService");
        if (loadCls && clsName) fgsCls = static_cast<jclass>(env->CallObjectMethod(loader, loadCls, clsName));
    }
    if (env->ExceptionCheck()) { env->ExceptionClear(); goto done; }
    if (fgsCls) {
        jmethodID m = env->GetStaticMethodID(fgsCls, "isRunning", "()Z");
        if (m) {
            jboolean res = env->CallStaticBooleanMethod(fgsCls, m);
            if (!env->ExceptionCheck()) {
                running = (res == JNI_TRUE);
                g_fgs_active.store(running);
            } else {
                env->ExceptionClear();
            }
        }
    }
done:
    if (fgsCls) env->DeleteLocalRef(fgsCls);
    if (clsName) env->DeleteLocalRef(clsName);
    if (loaderCls) env->DeleteLocalRef(loaderCls);
    if (loader) env->DeleteLocalRef(loader);
    if (ctxCls) env->DeleteLocalRef(ctxCls);
    if (attached) vm->DetachCurrentThread();
    return running;
}

static void touch_android_wakelock(int64_t duration_ms = 600000) {
    int64_t now = monotonic_ms();
    int64_t last = g_last_wakelock_ms.load();
    if (last > 0 && (now - last) < 60000) return;
    g_last_wakelock_ms.store(now);

    JavaVM *vm = QtAndroidPrivate::javaVM();
    jobject ctx = QtAndroidPrivate::activity();
    if (!ctx) ctx = QtAndroidPrivate::context();
    if (!vm || !ctx) return;

    JNIEnv *env = nullptr;
    bool attached = false;
    jint get_rc = vm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6);
    if (get_rc == JNI_EDETACHED) {
        if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK) return;
        attached = true;
    } else if (get_rc != JNI_OK || !env) {
        return;
    }

    jclass ctxCls = env->GetObjectClass(ctx);
    jobject loader = nullptr;
    jclass loaderCls = nullptr;
    jstring clsName = nullptr;
    jclass fgsCls = nullptr;
    if (ctxCls) {
        jmethodID getCl = env->GetMethodID(ctxCls, "getClassLoader", "()Ljava/lang/ClassLoader;");
        if (getCl) loader = env->CallObjectMethod(ctx, getCl);
    }
    if (env->ExceptionCheck()) { env->ExceptionClear(); goto done_wl; }
    if (loader) {
        loaderCls = env->GetObjectClass(loader);
        jmethodID loadCls = loaderCls ? env->GetMethodID(loaderCls, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;") : nullptr;
        clsName = env->NewStringUTF("org.krita.android.McpForegroundService");
        if (loadCls && clsName) fgsCls = static_cast<jclass>(env->CallObjectMethod(loader, loadCls, clsName));
    }
    if (env->ExceptionCheck()) { env->ExceptionClear(); goto done_wl; }
    if (fgsCls) {
        jmethodID m = env->GetStaticMethodID(fgsCls, "touchWakeLock", "(Landroid/content/Context;J)V");
        if (m) {
            env->CallStaticVoidMethod(fgsCls, m, ctx, static_cast<jlong>(duration_ms));
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
    }
done_wl:
    if (fgsCls) env->DeleteLocalRef(fgsCls);
    if (clsName) env->DeleteLocalRef(clsName);
    if (loaderCls) env->DeleteLocalRef(loaderCls);
    if (loader) env->DeleteLocalRef(loader);
    if (ctxCls) env->DeleteLocalRef(ctxCls);
    if (attached) vm->DetachCurrentThread();
}

static bool call_fgs_bool(const char *method_name, bool pass_ctx, bool fallback) {
    JavaVM *vm = QtAndroidPrivate::javaVM();
    jobject ctx = QtAndroidPrivate::activity();
    if (!ctx) ctx = QtAndroidPrivate::context();
    if (!vm || (!ctx && pass_ctx)) return fallback;
    if (!ctx) return fallback;

    JNIEnv *env = nullptr;
    bool attached = false;
    jint get_rc = vm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6);
    if (get_rc == JNI_EDETACHED) {
        if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK) return fallback;
        attached = true;
    } else if (get_rc != JNI_OK || !env) {
        return fallback;
    }

    bool res_val = fallback;
    jclass ctxCls = env->GetObjectClass(ctx);
    jobject loader = nullptr;
    jclass loaderCls = nullptr;
    jstring clsName = nullptr;
    jclass fgsCls = nullptr;
    if (ctxCls) {
        jmethodID getCl = env->GetMethodID(ctxCls, "getClassLoader", "()Ljava/lang/ClassLoader;");
        if (getCl) loader = env->CallObjectMethod(ctx, getCl);
    }
    if (env->ExceptionCheck()) { env->ExceptionClear(); goto done_b; }
    if (loader) {
        loaderCls = env->GetObjectClass(loader);
        jmethodID loadCls = loaderCls ? env->GetMethodID(loaderCls, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;") : nullptr;
        clsName = env->NewStringUTF("org.krita.android.McpForegroundService");
        if (loadCls && clsName) fgsCls = static_cast<jclass>(env->CallObjectMethod(loader, loadCls, clsName));
    }
    if (env->ExceptionCheck()) { env->ExceptionClear(); goto done_b; }
    if (fgsCls) {
        const char *sig = pass_ctx ? "(Landroid/content/Context;)Z" : "()Z";
        jmethodID m = env->GetStaticMethodID(fgsCls, method_name, sig);
        if (m) {
            jboolean jb = pass_ctx ? env->CallStaticBooleanMethod(fgsCls, m, ctx) : env->CallStaticBooleanMethod(fgsCls, m);
            if (!env->ExceptionCheck()) res_val = (jb == JNI_TRUE);
            else env->ExceptionClear();
        }
    }
done_b:
    if (fgsCls) env->DeleteLocalRef(fgsCls);
    if (clsName) env->DeleteLocalRef(clsName);
    if (loaderCls) env->DeleteLocalRef(loaderCls);
    if (loader) env->DeleteLocalRef(loader);
    if (ctxCls) env->DeleteLocalRef(ctxCls);
    if (attached) vm->DetachCurrentThread();
    return res_val;
}

static int64_t call_fgs_long(const char *method_name) {
    JavaVM *vm = QtAndroidPrivate::javaVM();
    jobject ctx = QtAndroidPrivate::activity();
    if (!ctx) ctx = QtAndroidPrivate::context();
    if (!vm || !ctx) return 0;

    JNIEnv *env = nullptr;
    bool attached = false;
    jint get_rc = vm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6);
    if (get_rc == JNI_EDETACHED) {
        if (vm->AttachCurrentThread(&env, nullptr) != JNI_OK) return 0;
        attached = true;
    } else if (get_rc != JNI_OK || !env) {
        return 0;
    }

    int64_t res_val = 0;
    jclass ctxCls = env->GetObjectClass(ctx);
    jobject loader = nullptr;
    jclass loaderCls = nullptr;
    jstring clsName = nullptr;
    jclass fgsCls = nullptr;
    if (ctxCls) {
        jmethodID getCl = env->GetMethodID(ctxCls, "getClassLoader", "()Ljava/lang/ClassLoader;");
        if (getCl) loader = env->CallObjectMethod(ctx, getCl);
    }
    if (env->ExceptionCheck()) { env->ExceptionClear(); goto done_l; }
    if (loader) {
        loaderCls = env->GetObjectClass(loader);
        jmethodID loadCls = loaderCls ? env->GetMethodID(loaderCls, "loadClass", "(Ljava/lang/String;)Ljava/lang/Class;") : nullptr;
        clsName = env->NewStringUTF("org.krita.android.McpForegroundService");
        if (loadCls && clsName) fgsCls = static_cast<jclass>(env->CallObjectMethod(loader, loadCls, clsName));
    }
    if (env->ExceptionCheck()) { env->ExceptionClear(); goto done_l; }
    if (fgsCls) {
        jmethodID m = env->GetStaticMethodID(fgsCls, method_name, "()J");
        if (m) {
            jlong jl = env->CallStaticLongMethod(fgsCls, m);
            if (!env->ExceptionCheck()) res_val = static_cast<int64_t>(jl);
            else env->ExceptionClear();
        }
    }
done_l:
    if (fgsCls) env->DeleteLocalRef(fgsCls);
    if (clsName) env->DeleteLocalRef(clsName);
    if (loaderCls) env->DeleteLocalRef(loaderCls);
    if (loader) env->DeleteLocalRef(loader);
    if (ctxCls) env->DeleteLocalRef(ctxCls);
    if (attached) vm->DetachCurrentThread();
    return res_val;
}

static bool is_android_wakelock_held() { return call_fgs_bool("isWakeLockHeld", false, false); }
static bool is_android_screen_interactive() { return call_fgs_bool("isScreenInteractive", true, true); }
static bool is_android_device_locked() { return call_fgs_bool("isDeviceLocked", true, false); }
static bool is_android_screen_ready_for_view() { return call_fgs_bool("isScreenReadyForView", true, true); }
static bool is_android_battery_opt_ignored() { return call_fgs_bool("isBatteryOptimizationIgnored", true, true); }
static bool kickstart_qt_if_locked() { return call_fgs_bool("ensureQtStarted", false, false); }
static bool request_android_battery_exemption() { return call_fgs_bool("requestIgnoreBatteryOptimizations", true, false); }

static QPainter::CompositionMode composition_mode_from_name(const std::string &m) {
    if (m == "clear") return QPainter::CompositionMode_Clear;
    if (m == "source") return QPainter::CompositionMode_Source;
    if (m == "plus" || m == "add") return QPainter::CompositionMode_Plus;
    if (m == "multiply") return QPainter::CompositionMode_Multiply;
    if (m == "screen") return QPainter::CompositionMode_Screen;
    if (m == "overlay") return QPainter::CompositionMode_Overlay;
    if (m == "darken") return QPainter::CompositionMode_Darken;
    if (m == "lighten") return QPainter::CompositionMode_Lighten;
    if (m == "hard_light") return QPainter::CompositionMode_HardLight;
    if (m == "soft_light") return QPainter::CompositionMode_SoftLight;
    if (m == "difference") return QPainter::CompositionMode_Difference;
    return QPainter::CompositionMode_SourceOver;
}

static bool parse_svg_path_into(const std::string &d, QPainterPath &path, double ox = 0.0, double oy = 0.0) {
    size_t i = 0, n = d.size();
    auto skip_sep = [&]() {
        while (i < n && (std::isspace(static_cast<unsigned char>(d[i])) || d[i] == ',')) ++i;
    };
    auto read_num = [&](double &out) -> bool {
        skip_sep();
        if (i >= n) return false;
        const char *start = d.c_str() + i;
        char *end = nullptr;
        double v = std::strtod(start, &end);
        if (end == start) return false;
        out = v;
        i = static_cast<size_t>(end - d.c_str());
        return true;
    };

    double cx = 0.0, cy = 0.0, sx = 0.0, sy = 0.0;
    char cmd = 0;
    bool any = false;
    while (true) {
        skip_sep();
        if (i >= n) break;
        char ch = d[i];
        if (std::isalpha(static_cast<unsigned char>(ch))) {
            cmd = ch;
            ++i;
        } else if (!cmd) {
            break;
        }

        if (cmd == 'Z' || cmd == 'z') {
            path.closeSubpath();
            cx = sx;
            cy = sy;
            cmd = 0;
            any = true;
            continue;
        }

        bool rel = std::islower(static_cast<unsigned char>(cmd)) != 0;
        char uc = static_cast<char>(std::toupper(static_cast<unsigned char>(cmd)));
        if (uc == 'M' || uc == 'L') {
            double x = 0, y = 0;
            if (!read_num(x) || !read_num(y)) break;
            if (rel) { x += cx; y += cy; }
            if (uc == 'M') {
                path.moveTo(QPointF(x - ox, y - oy));
                sx = x; sy = y;
                cmd = rel ? 'l' : 'L';
            } else {
                path.lineTo(QPointF(x - ox, y - oy));
            }
            cx = x; cy = y;
            any = true;
        } else if (uc == 'H') {
            double x = 0;
            if (!read_num(x)) break;
            if (rel) x += cx;
            path.lineTo(QPointF(x - ox, cy - oy));
            cx = x;
            any = true;
        } else if (uc == 'V') {
            double y = 0;
            if (!read_num(y)) break;
            if (rel) y += cy;
            path.lineTo(QPointF(cx - ox, y - oy));
            cy = y;
            any = true;
        } else if (uc == 'Q') {
            double x1 = 0, y1 = 0, x = 0, y = 0;
            if (!read_num(x1) || !read_num(y1) || !read_num(x) || !read_num(y)) break;
            if (rel) { x1 += cx; y1 += cy; x += cx; y += cy; }
            path.quadTo(QPointF(x1 - ox, y1 - oy), QPointF(x - ox, y - oy));
            cx = x; cy = y;
            any = true;
        } else if (uc == 'C') {
            double x1 = 0, y1 = 0, x2 = 0, y2 = 0, x = 0, y = 0;
            if (!read_num(x1) || !read_num(y1) || !read_num(x2) || !read_num(y2) || !read_num(x) || !read_num(y)) break;
            if (rel) { x1 += cx; y1 += cy; x2 += cx; y2 += cy; x += cx; y += cy; }
            path.cubicTo(QPointF(x1 - ox, y1 - oy), QPointF(x2 - ox, y2 - oy), QPointF(x - ox, y - oy));
            cx = x; cy = y;
            any = true;
        } else {
            break;
        }
    }
    return any;
}

static std::string read_scale_config() {
    FILE *f = std::fopen("/sdcard/Android/data/org.krita/files/krita_phone_scale.txt", "r");
    if (!f) f = std::fopen("/storage/emulated/0/Android/data/org.krita/files/krita_phone_scale.txt", "r");
    if (f) {
        char buf[32] = {0};
        if (std::fgets(buf, sizeof(buf), f)) {
            double v = std::atof(buf);
            if (v >= 0.75 && v <= 4.0) {
                std::fclose(f);
                g_phone_scale = v;
                char out[32];
                snprintf(out, sizeof(out), "%.2f", v);
                return out;
            }
        }
        std::fclose(f);
    }
    g_phone_scale = 1.55;
    return "1.55";
}

// Helper: find node recursively by name
static Node *find_node_by_name(Node *root, const std::string &name) {
    if (!root) return nullptr;
    QList<Node *> children = root->childNodes();
    for (int i = 0; i < children.size(); ++i) {
        Node *n = children.at(i);
        if (!n) continue;
        if (n->name().toStd() == name) return n;
        Node *found = find_node_by_name(n, name);
        if (found) return found;
    }
    return nullptr;
}

static Node *resolve_target_node(Document *doc, const json::Value &params) {
    if (!doc) return nullptr;
    std::string lname = params.get("layer_name").as_string();
    if (lname.empty()) lname = params.get("name").as_string();
    if (!lname.empty()) {
        Node *n = doc->nodeByName(QString(lname));
        if (n) return n;
        n = find_node_by_name(doc->rootNode(), lname);
        if (n) return n;
    }
    return doc->activeNode();
}

static json::Value serialize_node(Node *n, bool include_children = true) {
    if (!n) return json::Value(nullptr);
    json::Object obj;
    obj["name"] = json::Value(n->name().toStd());
    obj["type"] = json::Value(n->type().toStd());
    obj["visible"] = json::Value(n->visible());
    obj["opacity"] = json::Value(n->opacity());
    obj["blending_mode"] = json::Value(n->blendingMode().toStd());
    obj["locked"] = json::Value(n->locked());
    obj["alpha_locked"] = json::Value(n->alphaLocked());
    obj["inherit_alpha"] = json::Value(n->inheritAlpha());
    obj["color_model"] = json::Value(n->colorModel().toStd());
    obj["color_depth"] = json::Value(n->colorDepth().toStd());
    QRect b = n->bounds();
    obj["bounds"] = json::Object{
        {"x", json::Value(b.x())},
        {"y", json::Value(b.y())},
        {"width", json::Value(b.width())},
        {"height", json::Value(b.height())}
    };
    QPoint p = n->position();
    obj["position"] = json::Object{{"x", json::Value(p.xp)}, {"y", json::Value(p.yp)}};
    if (include_children) {
        json::Array ch;
        QList<Node *> children = n->childNodes();
        for (int i = 0; i < children.size(); ++i) {
            ch.push_back(serialize_node(children.at(i), true));
        }
        obj["children"] = json::Value(std::move(ch));
    }
    return json::Value(std::move(obj));
}

// ============================================================================
// Live Document & View ABI Helpers (Zero Use-After-Free on QPointer<KisDocument>)
// ============================================================================
struct QtExternalRefCountData {
    int weakref;
    int strongref;
};

struct DocumentPrivateAbi {
    QtExternalRefCountData *wp_d;
    KisDocument *wp_value;
    bool owns_document;
};

static KisDocument *get_live_kis_document(Document *doc) {
    if (!doc) return nullptr;
    auto *priv = *reinterpret_cast<DocumentPrivateAbi *const *>(
        reinterpret_cast<const char *>(doc) + 0x10);
    if (!priv || !priv->wp_d) return nullptr;
    // Qt5 QPointer<QObject> initializes strongref to -1 while alive, and sets it to 0 on QObject destruction.
    if (__atomic_load_n(&priv->wp_d->strongref, __ATOMIC_ACQUIRE) == 0) return nullptr;
    return priv->wp_value;
}

static bool is_document_alive(Document *doc) {
    return get_live_kis_document(doc) != nullptr;
}

static bool is_view_valid(View *v) {
    return v && v->canvas() != nullptr;
}

// RAII wrapper for Document* returned by resolve_active_doc():
// deletes temporary Krita::activeDocument() wrappers (ownsDocument==false) via deleteLater()
// without touching bridge-owned bg_doc_ / pending_view_docs_ wrappers.
struct ActiveDocGuard {
    Document *doc = nullptr;
    bool release_wrapper = false;
    ActiveDocGuard() = default;
    ActiveDocGuard(Document *d, bool rel) : doc(d), release_wrapper(rel) {}
    ActiveDocGuard(const ActiveDocGuard &) = delete;
    ActiveDocGuard &operator=(const ActiveDocGuard &) = delete;
    ActiveDocGuard(ActiveDocGuard &&o) noexcept : doc(o.doc), release_wrapper(o.release_wrapper) {
        o.doc = nullptr;
        o.release_wrapper = false;
    }
    ~ActiveDocGuard() {
        if (release_wrapper && doc) {
            doc->deleteLater();
        }
    }
    Document *get() const { return doc; }
    explicit operator bool() const { return doc != nullptr; }
};

// ============================================================================
// KritaPhoneMcpBridge (Main-Thread QObject)
// ============================================================================
class KritaPhoneMcpBridge : public QObject {
    int timer_id_ = 0;
    int attach_timer_id_ = 0;
    int64_t last_seen_unlock_ms_ = 0;
    bool ui_initialized_ = false;
    bool last_portrait_ = true;
    bool dispatching_ = false;
    bool pending_layout_update_ = false;
    QMainWindow *main_win_ = nullptr;
    QToolBar *quick_bar_ = nullptr;
    Document *bg_doc_ = nullptr;
    bool bg_doc_needs_view_ = false;
    std::vector<Document *> pending_view_docs_;
    std::deque<std::shared_ptr<McpRequest>> deferred_queue_;

    bool can_attach_view_now() const {
        return QGuiApplication::applicationState() == Qt::ApplicationActive && is_android_screen_ready_for_view();
    }

    void prune_dead_docs() {
        KisPart *kp = (KisPart::exists() && KisPart::instance()) ? KisPart::instance() : nullptr;
        std::vector<Document *> kept;
        std::vector<KisDocument *> seen_kis;
        std::vector<Document *> to_delete;
        auto mark_delete_once = [&](Document *d) {
            if (!d) return;
            if (std::find(to_delete.begin(), to_delete.end(), d) == to_delete.end()) {
                to_delete.push_back(d);
            }
        };

        for (Document *d : pending_view_docs_) {
            if (!d) continue;
            KisDocument *kd = get_live_kis_document(d);
            if (!kd) {
                mark_delete_once(d);
                continue;
            }
            if (kp && kp->viewCount(kd) > 0) {
                d->setOwnsDocument(false);
                mark_delete_once(d);
                continue;
            }
            if (std::find(seen_kis.begin(), seen_kis.end(), kd) != seen_kis.end()) {
                d->setOwnsDocument(false);
                mark_delete_once(d);
                continue;
            }
            seen_kis.push_back(kd);
            kept.push_back(d);
        }
        pending_view_docs_.swap(kept);

        if (bg_doc_) {
            KisDocument *kd = get_live_kis_document(bg_doc_);
            if (!kd) {
                mark_delete_once(bg_doc_);
                bg_doc_ = nullptr;
                bg_doc_needs_view_ = false;
            } else if (kp && kp->viewCount(kd) > 0) {
                bg_doc_->setOwnsDocument(false);
                mark_delete_once(bg_doc_);
                bg_doc_ = nullptr;
                bg_doc_needs_view_ = false;
            }
        }
        if (!bg_doc_ && !pending_view_docs_.empty()) {
            bg_doc_ = pending_view_docs_.back();
            bg_doc_needs_view_ = true;
        }
        for (Document *d : to_delete) {
            d->deleteLater();
        }
    }

    ActiveDocGuard resolve_active_doc(Krita *k) {
        prune_dead_docs();
        if (bg_doc_needs_view_ && bg_doc_ && is_document_alive(bg_doc_)) {
            return ActiveDocGuard(bg_doc_, false);
        }
        if (k) {
            if (Document *d = k->activeDocument()) {
                if (is_document_alive(d)) {
                    return ActiveDocGuard(d, true);
                }
                d->deleteLater();
            }
        }
        if (!pending_view_docs_.empty() && is_document_alive(pending_view_docs_.back())) {
            bg_doc_ = pending_view_docs_.back();
            bg_doc_needs_view_ = true;
            return ActiveDocGuard(bg_doc_, false);
        }
        return ActiveDocGuard(nullptr, false);
    }

    void schedule_idle_maintenance(int delay_ms = 350) {
        if (attach_timer_id_ != 0) {
            killTimer(attach_timer_id_);
            attach_timer_id_ = 0;
        }
        attach_timer_id_ = startTimer(delay_ms);
    }

    void attach_one_pending_view() {
        if (!can_attach_view_now()) return;
        if (dispatching_ || g_in_flight_requests.load() > 0 || !deferred_queue_.empty()) return;
        prune_dead_docs();
        if (pending_view_docs_.empty()) return;
        Krita *k = Krita::instance();
        Window *win = k ? k->activeWindow() : nullptr;
        if (!win) return;

        Document *d = pending_view_docs_.front();
        pending_view_docs_.erase(pending_view_docs_.begin());
        if (!d) return;

        KisDocument *kd = get_live_kis_document(d);
        KisPart *kp = (KisPart::exists() && KisPart::instance()) ? KisPart::instance() : nullptr;
        if (kd && (!kp || kp->viewCount(kd) == 0)) {
            d->waitForDone();
            if (is_document_alive(d)) {
                win->addView(d);
                k->setActiveDocument(d);
                LOGI("Safely attached deferred background view on resume (remaining=%zu)", pending_view_docs_.size());
            }
        }
        if (bg_doc_ == d) {
            bg_doc_ = nullptr;
            bg_doc_needs_view_ = false;
        }
        d->setOwnsDocument(false);
        d->deleteLater();
        prune_dead_docs();
    }

    QToolButton *btn_dockers_ = nullptr;
    QToolButton *btn_canvas_ = nullptr;
    QToolButton *btn_layout_ = nullptr;
    QToolButton *btn_undo_ = nullptr;
    QToolButton *btn_redo_ = nullptr;
    QToolButton *btn_zoom_ = nullptr;
    QToolButton *btn_save_ = nullptr;
    QToolButton *btn_mcp_ = nullptr;

    void show_toast(const std::string &msg) {
        Krita *k = Krita::instance();
        if (!k || !k->activeWindow()) return;
        View *v = k->activeWindow()->activeView();
        if (is_view_valid(v)) {
            QIcon empty_icon;
            v->showFloatingMessage(QString(msg), empty_icon, 2500, 1);
        }
    }

    void trigger_krita_action(const std::string &id) {
        Krita *k = Krita::instance();
        if (!k) return;
        QAction *act = k->action(QString(id));
        if (act) act->activate(QAction::Trigger);
    }

    void clamp_dialog_to_screen(QWidget *dlg) {
        QScreen *scr = QGuiApplication::primaryScreen();
        if (!scr || !dlg) return;
        QRect avail = scr->availableGeometry();
        int aw = avail.width();
        int ah = avail.height();
        if (aw <= 100 || ah <= 100) return;

        QRect fg = dlg->frameGeometry();
        int max_w = std::max(280, aw - 16);
        int max_h = std::max(280, ah - 24);
        int nw = std::min(fg.width() > 0 ? fg.width() : max_w, max_w);
        int nh = std::min(fg.height() > 0 ? fg.height() : max_h, max_h);
        int nx = avail.x() + std::max(8, (aw - nw) / 2);
        int ny = avail.y() + std::max(8, (ah - nh) / 2);
        if (fg.width() > max_w || fg.height() > max_h || fg.x() < avail.x() || fg.y() < avail.y()) {
            dlg->setGeometry(QRect(nx, ny, nw, nh));
        }
    }

    void apply_smartphone_layout(QMainWindow *mw) {
        if (!mw) return;
        QRect fg = mw->frameGeometry();
        bool portrait = fg.height() >= fg.width();
        last_portrait_ = portrait;

        mw->setIconSize(QSize(18, 18));

        // Compact all existing toolbars
        QList<void *> toolbars;
        qt_qFindChildren_helper(mw, QString(), QToolBar::staticMetaObject, &toolbars, Qt::FindChildrenRecursively);
        for (int i = 0; i < toolbars.size(); ++i) {
            QToolBar *tb = static_cast<QToolBar *>(toolbars.at(i));
            if (tb) tb->setIconSize(QSize(18, 18));
        }

        // Tabify dockers cleanly into Bottom (portrait) or Right (landscape)
        QList<void *> docks;
        qt_qFindChildren_helper(mw, QString(), QDockWidget::staticMetaObject, &docks, Qt::FindChildrenRecursively);
        Qt::DockWidgetArea target_area = portrait ? Qt::BottomDockWidgetArea : Qt::RightDockWidgetArea;
        QDockWidget *first_tab = nullptr;
        for (int i = 0; i < docks.size(); ++i) {
            QDockWidget *dw = static_cast<QDockWidget *>(docks.at(i));
            if (!dw) continue;
            std::string oname = dw->objectName().toStd();
            dw->setFloating(false);
            if (oname == "ToolBox") {
                mw->addDockWidget(Qt::LeftDockWidgetArea, dw);
                continue;
            }
            mw->addDockWidget(target_area, dw);
            if (!first_tab) {
                first_tab = dw;
            } else {
                mw->tabifyDockWidget(first_tab, dw);
            }
            // Keep essential dockers (KisLayerBox, ColorSelectorNg, PresetDocker) accessible, hide clutter
            if (oname != "KisLayerBox" && oname != "ColorSelectorNg" && oname != "PresetDocker" && oname != "sharedtooldocker") {
                dw->hide();
            }
        }
    }

    void setup_quick_bar(QMainWindow *mw) {
        if (quick_bar_ || !mw) return;
        quick_bar_ = new QToolBar(QString("SmartphoneQuickBar"), mw);
        quick_bar_->setObjectName(QString("SmartphoneQuickBar"));
        quick_bar_->setMovable(false);
        quick_bar_->setIconSize(QSize(18, 18));
        quick_bar_->setStyleSheet(QString(
            "QToolBar { background: #222228; border-bottom: 1px solid #3c3c48; spacing: 5px; padding: 3px; }"
            "QToolButton { background: #343440; color: #f2f2f7; border: 1px solid #525264; border-radius: 5px; padding: 5px 9px; min-height: 26px; font-size: 11px; }"
            "QToolButton:pressed { background: #5a8dee; }"
        ));

        auto make_btn = [&](const char *label) -> QToolButton * {
            QToolButton *b = new QToolButton(quick_bar_);
            b->setText(QString(label));
            b->installEventFilter(this);
            quick_bar_->addWidget(b);
            return b;
        };

        btn_dockers_ = make_btn("Dockers");
        btn_canvas_ = make_btn("Canvas");
        btn_layout_ = make_btn("PhoneFit");
        btn_undo_ = make_btn("Undo");
        btn_redo_ = make_btn("Redo");
        btn_zoom_ = make_btn("FitZoom");
        btn_save_ = make_btn("Save");
        btn_mcp_ = make_btn("MCP:9876");
        btn_mcp_->setStyleSheet(QString(
            "QToolButton { background: #1f4d36; color: #d1fae5; border: 1px solid #34d399; border-radius: 5px; padding: 5px 9px; min-height: 26px; font-size: 11px; }"
        ));

        mw->addToolBar(Qt::TopToolBarArea, quick_bar_);
        quick_bar_->show();
    }

    void try_init_ui() {
        if (ui_initialized_) return;
        Krita *k = Krita::instance();
        if (!k) return;
        Window *win = k->activeWindow();
        if (!win) return;
        QMainWindow *mw = win->qwindow();
        if (!mw) return;

        main_win_ = mw;
        ui_initialized_ = true;
        g_ui_ready.store(true);
        if (timer_id_) {
            killTimer(timer_id_);
            timer_id_ = 0;
        }

        if (QCoreApplication::instance()) {
            QCoreApplication::instance()->installEventFilter(this);
        }
        setup_quick_bar(mw);
        apply_smartphone_layout(mw);
        set_android_foreground_service(true, 9876);
        LOGI("Smartphone UI & QuickBar initialized (scale=%.2f)", g_phone_scale);
    }

    // Execute a single MCP JSON request on the Qt main thread
    std::string dispatch_command(const std::string &raw, bool defer_refresh = false) {
        json::Value req;
        if (!json::parse(raw, req) || !req.is_object()) {
            return json::dump(json::Object{
                {"status", json::Value("error")},
                {"error", json::Value("Invalid JSON request")}
            });
        }
        std::string cmd = req.get("command").as_string();
        if (cmd.empty()) cmd = req.get("type").as_string();
        const json::Value &params = req.has("params") ? req.get("params") : req;

        Krita *k = Krita::instance();
        if (!k) {
            return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("Krita::instance() is null")}});
        }

        prune_dead_docs();

        auto maybe_refresh = [&](Document *d) {
            if (d && !defer_refresh && is_document_alive(d)) d->refreshProjection();
        };

        json::Object result;
        try {
            if (cmd == "ping" || cmd == "get_krita_info") {
                bool fgs_live = is_android_foreground_service_running();
                result["krita_version"] = json::Value(k->version().toStd());
                result["ui_ready"] = json::Value(ui_initialized_);
                result["phone_scale"] = json::Value(g_phone_scale);
                result["mcp_port"] = json::Value(9876);
                result["foreground_service_active"] = json::Value(fgs_live);
                result["wake_lock_held"] = json::Value(is_android_wakelock_held());
                result["battery_optimization_ignored"] = json::Value(is_android_battery_opt_ignored());
                result["screen_interactive"] = json::Value(is_android_screen_interactive());
                result["device_locked"] = json::Value(is_android_device_locked());
                Qt::ApplicationState app_st = QGuiApplication::applicationState();
                const char *st_name = (app_st == Qt::ApplicationActive) ? "active"
                    : (app_st == Qt::ApplicationInactive) ? "inactive"
                    : (app_st == Qt::ApplicationHidden) ? "hidden" : "suspended";
                result["app_state"] = json::Value(st_name);
                result["deferred_views_count"] = json::Value(static_cast<int>(pending_view_docs_.size()));
                result["in_flight_requests"] = json::Value(g_in_flight_requests.load());
                result["total_requests"] = json::Value(static_cast<double>(g_total_requests.load()));
                if (QScreen *scr = QGuiApplication::primaryScreen()) {
                    QRect sg = scr->geometry();
                    QRect ag = scr->availableGeometry();
                    result["screen"] = json::Object{
                        {"width", json::Value(sg.width())},
                        {"height", json::Value(sg.height())},
                        {"available_width", json::Value(ag.width())},
                        {"available_height", json::Value(ag.height())},
                        {"orientation", json::Value(ag.height() >= ag.width() ? "portrait" : "landscape")}
                    };
                }
                int doc_count = (KisPart::exists() && KisPart::instance()) ? KisPart::instance()->documentCount() : 0;
                result["open_documents_count"] = json::Value(doc_count);
                ActiveDocGuard doc_guard = resolve_active_doc(k);
                Document *doc = doc_guard.get();
                if (doc && is_document_alive(doc)) {
                    result["active_document"] = json::Object{
                        {"name", json::Value(doc->name().toStd())},
                        {"width", json::Value(doc->width())},
                        {"height", json::Value(doc->height())},
                        {"resolution", json::Value(doc->resolution())},
                        {"color_model", json::Value(doc->colorModel().toStd())},
                        {"color_depth", json::Value(doc->colorDepth().toStd())}
                    };
                }
                if (k->activeWindow()) {
                    View *v = k->activeWindow()->activeView();
                    if (is_view_valid(v)) {
                        json::Object vobj;
                        vobj["brush_size"] = json::Value(v->brushSize());
                        vobj["painting_opacity"] = json::Value(v->paintingOpacity());
                        vobj["painting_flow"] = json::Value(v->paintingFlow());
                        vobj["eraser_mode"] = json::Value(v->eraserMode());
                        vobj["blending_mode"] = json::Value(v->currentBlendingMode().toStd());
                        if (v->currentBrushPreset()) vobj["brush_preset"] = json::Value(v->currentBrushPreset()->name().toStd());
                        if (v->foregroundColor()) vobj["foreground_color"] = json::Value(v->foregroundColor()->toQString().toStd());
                        if (v->backgroundColor()) vobj["background_color"] = json::Value(v->backgroundColor()->toQString().toStd());
                        if (v->canvas()) {
                            vobj["zoom_level"] = json::Value(v->canvas()->zoomLevel());
                            vobj["rotation"] = json::Value(v->canvas()->rotation());
                        }
                        result["active_view"] = json::Value(std::move(vobj));
                    }
                }
            } else if (cmd == "get_document_info") {
                ActiveDocGuard doc_guard = resolve_active_doc(k);
                Document *doc = doc_guard.get();
                if (!doc) return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("No active document")}});
                result["name"] = json::Value(doc->name().toStd());
                result["file_name"] = json::Value(doc->fileName().toStd());
                result["width"] = json::Value(doc->width());
                result["height"] = json::Value(doc->height());
                result["resolution"] = json::Value(doc->resolution());
                result["color_model"] = json::Value(doc->colorModel().toStd());
                result["color_depth"] = json::Value(doc->colorDepth().toStd());
                result["color_profile"] = json::Value(doc->colorProfile().toStd());
                result["modified"] = json::Value(doc->modified());
                result["background_color"] = json::Value(doc->backgroundColor().name().toStd());
                if (doc->activeNode()) result["active_layer"] = json::Value(doc->activeNode()->name().toStd());
                result["layers"] = serialize_node(doc->rootNode(), true);
            } else if (cmd == "get_layer_info") {
                ActiveDocGuard doc_guard = resolve_active_doc(k);
                Document *doc = doc_guard.get();
                if (!doc) return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("No active document")}});
                doc->waitForDone();
                Node *n = resolve_target_node(doc, params);
                if (!n) return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("Layer not found")}});
                result["layer"] = serialize_node(n, true);
                if (params.get("include_svg").as_bool(false)) {
                    if (void *vl = n->qt_metacast("VectorLayer")) {
                        result["svg"] = json::Value(static_cast<VectorLayer *>(vl)->toSvg().toStd());
                    }
                }
            } else if (cmd == "create_document") {
                int w = std::max(1, params.get("width").as_int(1080));
                int h = std::max(1, params.get("height").as_int(1920));
                std::string name = params.get("name").as_string("Untitled");
                std::string cmodel = params.get("color_model").as_string("RGBA");
                std::string cdepth = params.get("color_depth").as_string("U8");
                std::string prof = params.get("profile").as_string("sRGB-elle-V2-srgbtrc.icc");
                double res = params.get("resolution").as_double(300.0);

                Document *doc = k->createDocument(w, h, QString(name), QString(cmodel), QString(cdepth), QString(prof), res);
                if (!doc) return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("createDocument returned null")}});
                std::string bg = params.get("background_color").as_string();
                if (!bg.empty()) doc->setBackgroundColor(parseColor(bg, QColor(Qt::white)));
                result["name"] = json::Value(doc->name().toStd());
                result["width"] = json::Value(doc->width());
                result["height"] = json::Value(doc->height());
                bool in_fg = can_attach_view_now();
                if (in_fg && k->activeWindow()) {
                    k->activeWindow()->addView(doc);
                    k->setActiveDocument(doc);
                    bg_doc_ = nullptr;
                    bg_doc_needs_view_ = false;
                    maybe_refresh(doc);
                    doc->setOwnsDocument(false);
                    doc->deleteLater();
                } else {
                    bg_doc_ = doc;
                    bg_doc_needs_view_ = true;
                    pending_view_docs_.push_back(doc);
                    result["deferred_view"] = json::Value(true);
                    maybe_refresh(doc);
                    if (attach_timer_id_ == 0) attach_timer_id_ = startTimer(1000);
                }
            } else if (cmd == "open_document") {
                std::string path = params.get("file_path").as_string();
                if (path.empty()) return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("Missing file_path")}});
                Document *doc = k->openDocument(QString(path));
                if (!doc) return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("Failed to open document")}});
                result["name"] = json::Value(doc->name().toStd());
                result["width"] = json::Value(doc->width());
                result["height"] = json::Value(doc->height());
                bool in_fg = can_attach_view_now();
                if (in_fg && k->activeWindow()) {
                    k->activeWindow()->addView(doc);
                    k->setActiveDocument(doc);
                    bg_doc_ = nullptr;
                    bg_doc_needs_view_ = false;
                    doc->setOwnsDocument(false);
                    doc->deleteLater();
                } else {
                    bg_doc_ = doc;
                    bg_doc_needs_view_ = true;
                    pending_view_docs_.push_back(doc);
                    result["deferred_view"] = json::Value(true);
                    if (attach_timer_id_ == 0) attach_timer_id_ = startTimer(1000);
                }
            } else if (cmd == "close_document") {
                bool force = params.get("force").as_bool(true);
                bool close_all = params.get("close_all").as_bool(false);
                auto close_one = [&](Document *d) -> bool {
                    if (!d || !is_document_alive(d)) return false;
                    d->waitForDone();
                    if (!is_document_alive(d)) return false;
                    if (force) d->setModified(false);
                    bool ok = d->close();
                    prune_dead_docs();
                    return ok;
                };
                int closed_count = 0;
                if (close_all) {
                    for (int guard_i = 0; guard_i < 64; ++guard_i) {
                        ActiveDocGuard dg = resolve_active_doc(k);
                        if (!dg) break;
                        if (close_one(dg.get())) ++closed_count;
                        else break;
                    }
                    result["closed"] = json::Value(closed_count > 0);
                } else {
                    ActiveDocGuard dg = resolve_active_doc(k);
                    bool ok = dg ? close_one(dg.get()) : false;
                    if (ok) closed_count = 1;
                    result["closed"] = json::Value(ok);
                }
                int rem = (KisPart::exists() && KisPart::instance()) ? KisPart::instance()->documentCount() : 0;
                result["closed_count"] = json::Value(closed_count);
                result["open_documents_count"] = json::Value(rem);
            } else if (cmd == "save_document" || cmd == "export_image") {
                ActiveDocGuard doc_guard = resolve_active_doc(k);
                Document *doc = doc_guard.get();
                if (!doc) return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("No active document")}});
                std::string path = params.get("file_path").as_string();
                doc->waitForDone();
                bool prev_k_batch = k->batchmode();
                bool prev_doc_batch = doc->batchmode();
                k->setBatchmode(true);
                doc->setBatchmode(true);
                bool ok = false;
                auto ends_with_ci = [&](const char *ext) -> bool {
                    size_t el = std::strlen(ext);
                    if (path.size() < el) return false;
                    for (size_t i = 0; i < el; ++i) {
                        if (std::tolower(static_cast<unsigned char>(path[path.size() - el + i])) != ext[i]) return false;
                    }
                    return true;
                };
                if (path.empty()) {
                    ok = doc->save();
                    path = doc->fileName().toStd();
                } else if (ends_with_ci(".kra") || ends_with_ci(".krz")) {
                    ok = doc->saveAs(QString(path));
                } else if (ends_with_ci(".png") || ends_with_ci(".jpg") || ends_with_ci(".jpeg") || ends_with_ci(".webp") || ends_with_ci(".bmp")) {
                    QImage img = doc->projection(0, 0, doc->width(), doc->height());
                    ok = img.save(QString(path));
                } else {
                    InfoObject cfg;
                    ok = doc->exportImage(QString(path), cfg);
                    if (!ok) {
                        QImage img = doc->projection(0, 0, doc->width(), doc->height());
                        ok = img.save(QString(path));
                    }
                }
                doc->setBatchmode(prev_doc_batch);
                k->setBatchmode(prev_k_batch);
                result["saved"] = json::Value(ok);
                result["file_path"] = json::Value(path);
            } else if (cmd == "create_layer") {
                ActiveDocGuard doc_guard = resolve_active_doc(k);
                Document *doc = doc_guard.get();
                if (!doc) return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("No active document")}});
                std::string lname = params.get("name").as_string("Layer");
                std::string ltype = params.get("type").as_string("paintlayer");
                if (ltype == "paint") ltype = "paintlayer";
                else if (ltype == "vector") ltype = "vectorlayer";
                else if (ltype == "group") ltype = "grouplayer";
                else if (ltype == "clone") ltype = "clonelayer";
                else if (ltype == "filter") ltype = "filterlayer";
                else if (ltype == "fill") ltype = "filllayer";
                Node *n = nullptr;
                if (ltype == "vectorlayer") n = doc->createVectorLayer(QString(lname));
                else if (ltype == "grouplayer") n = doc->createGroupLayer(QString(lname));
                else n = doc->createNode(QString(lname), QString(ltype));
                if (!n) return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("Failed to create layer")}});

                Node *parent = doc->rootNode();
                std::string pname = params.get("parent_name").as_string();
                if (!pname.empty()) {
                    Node *pn = find_node_by_name(doc->rootNode(), pname);
                    if (pn) parent = pn;
                }
                Node *above = nullptr;
                std::string aname = params.get("above_layer").as_string();
                if (!aname.empty()) above = find_node_by_name(doc->rootNode(), aname);
                parent->addChildNode(n, above);
                doc->setActiveNode(n);
                if (params.has("opacity")) n->setOpacity(params.get("opacity").as_int(255));
                if (params.has("blending_mode")) n->setBlendingMode(QString(params.get("blending_mode").as_string("normal")));
                if (params.has("visible")) n->setVisible(params.get("visible").as_bool(true));
                doc->refreshProjection();
                result["layer"] = serialize_node(n, false);
            } else if (cmd == "modify_layer") {
                ActiveDocGuard doc_guard = resolve_active_doc(k);
                Document *doc = doc_guard.get();
                if (!doc) return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("No active document")}});
                Node *n = resolve_target_node(doc, params);
                if (!n) return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("Layer not found")}});
                std::string op = params.get("operation").as_string("update");
                if (op == "delete" || op == "remove") {
                    result["removed"] = json::Value(n->remove());
                } else if (op == "duplicate") {
                    Node *dup = n->duplicate();
                    if (dup && n->parentNode()) n->parentNode()->addChildNode(dup, n);
                    result["layer"] = serialize_node(dup, false);
                } else if (op == "merge_down") {
                    Node *m = n->mergeDown();
                    result["layer"] = serialize_node(m, false);
                } else {
                    if (params.has("new_name")) n->setName(QString(params.get("new_name").as_string()));
                    if (params.has("visible")) n->setVisible(params.get("visible").as_bool(true));
                    if (params.has("opacity")) n->setOpacity(params.get("opacity").as_int(255));
                    if (params.has("blending_mode")) n->setBlendingMode(QString(params.get("blending_mode").as_string("normal")));
                    if (params.has("locked")) n->setLocked(params.get("locked").as_bool(false));
                    if (params.has("alpha_locked")) n->setAlphaLocked(params.get("alpha_locked").as_bool(false));
                    if (params.has("inherit_alpha")) n->setInheritAlpha(params.get("inherit_alpha").as_bool(false));
                    if (params.has("x") || params.has("y")) {
                        QPoint cur = n->position();
                        n->move(params.get("x").as_int(cur.xp), params.get("y").as_int(cur.yp));
                    }
                    if (params.get("set_active").as_bool(false)) doc->setActiveNode(n);
                    result["layer"] = serialize_node(n, false);
                }
                doc->refreshProjection();
            } else if (cmd == "set_brush_and_colors") {
                Window *win = k->activeWindow();
                View *v = win ? win->activeView() : nullptr;
                if (!is_view_valid(v)) return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("No active view")}});
                if (params.has("foreground_color")) {
                    ManagedColor *mc = ManagedColor::fromQColor(parseColor(params.get("foreground_color").as_string()), v->canvas());
                    if (mc) v->setForeGroundColor(mc);
                }
                if (params.has("background_color")) {
                    ManagedColor *mc = ManagedColor::fromQColor(parseColor(params.get("background_color").as_string()), v->canvas());
                    if (mc) v->setBackGroundColor(mc);
                }
                if (params.has("brush_size")) v->setBrushSize(params.get("brush_size").as_double(10.0));
                if (params.has("opacity")) v->setPaintingOpacity(params.get("opacity").as_double(1.0));
                if (params.has("flow")) v->setPaintingFlow(params.get("flow").as_double(1.0));
                if (params.has("rotation")) v->setBrushRotation(params.get("rotation").as_double(0.0));
                if (params.has("eraser_mode")) v->setEraserMode(params.get("eraser_mode").as_bool(false));
                if (params.has("blending_mode")) v->setCurrentBlendingMode(QString(params.get("blending_mode").as_string("normal")));
                if (params.has("brush_preset")) {
                    std::string target_preset = params.get("brush_preset").as_string();
                    QJSEngine eng;
                    QJSValue glob = eng.globalObject();
                    QQmlEngine::setObjectOwnership(k, QQmlEngine::CppOwnership);
                    glob.setProperty(QString("Krita"), eng.newQObject(k));
                    glob.setProperty(QString("activeView"), eng.newQObject(v));
                    glob.setProperty(QString("targetPreset"), eng.evaluate(QString(json::dump(json::Value(target_preset)))));
                    std::string js = "(function(){ var r = Krita.resources('preset'); "
                                     "if(!r) return ''; "
                                     "if(r[targetPreset]){ activeView.setCurrentBrushPreset(r[targetPreset]); return targetPreset; } "
                                     "var low = targetPreset.toLowerCase(); "
                                     "for(var key in r){ if(key.toLowerCase().indexOf(low)>=0){ activeView.setCurrentBrushPreset(r[key]); return key; } } "
                                     "return ''; })()";
                    QJSValue pres = eng.evaluate(QString(js));
                    result["brush_preset"] = json::Value(pres.toString().toStd());
                }
                result["brush_size"] = json::Value(v->brushSize());
                result["opacity"] = json::Value(v->paintingOpacity());
                result["eraser_mode"] = json::Value(v->eraserMode());
            } else if (cmd == "paint_strokes") {
                ActiveDocGuard doc_guard = resolve_active_doc(k);
                Document *doc = doc_guard.get();
                if (!doc) return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("No active document")}});
                Node *n = resolve_target_node(doc, params);
                if (!n) return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("Layer not found")}});
                std::string stroke_style = params.get("stroke_style").as_string("ForegroundColor");
                std::string fill_style = params.get("fill_style").as_string("None");
                const json::Value &strokes = params.get("strokes");
                int count = 0;
                if (strokes.is_array()) {
                    for (const auto &st : strokes.a) {
                        std::string kind = st.get("kind").as_string("line");
                        if (kind == "line") {
                            QPointF p1(st.get("x1").as_double(), st.get("y1").as_double());
                            QPointF p2(st.get("x2").as_double(), st.get("y2").as_double());
                            double pr1 = st.get("pressure1").as_double(1.0);
                            double pr2 = st.get("pressure2").as_double(1.0);
                            n->paintLine(p1, p2, pr1, pr2, QString(stroke_style));
                            ++count;
                        } else if (kind == "rect") {
                            QRectF r(st.get("x").as_double(), st.get("y").as_double(), st.get("width").as_double(), st.get("height").as_double());
                            n->paintRectangle(r, QString(stroke_style), QString(fill_style));
                            ++count;
                        } else if (kind == "ellipse") {
                            QRectF r(st.get("x").as_double(), st.get("y").as_double(), st.get("width").as_double(), st.get("height").as_double());
                            n->paintEllipse(r, QString(stroke_style), QString(fill_style));
                            ++count;
                        } else if (kind == "polygon" && st.get("points").is_array()) {
                            QList<QPointF> pts;
                            for (const auto &pt : st.get("points").a) {
                                pts.append(QPointF(pt.get("x").as_double(), pt.get("y").as_double()));
                            }
                            n->paintPolygon(pts, QString(stroke_style), QString(fill_style));
                            ++count;
                        } else if (kind == "path" && st.get("points").is_array() && !st.get("points").a.empty()) {
                            QPainterPath path;
                            const auto &parr = st.get("points").a;
                            path.moveTo(QPointF(parr[0].get("x").as_double(), parr[0].get("y").as_double()));
                            for (size_t i = 1; i < parr.size(); ++i) {
                                path.lineTo(QPointF(parr[i].get("x").as_double(), parr[i].get("y").as_double()));
                            }
                            if (st.get("closed").as_bool(false)) path.closeSubpath();
                            n->paintPath(path, QString(stroke_style), QString(fill_style));
                            ++count;
                        }
                    }
                }
                doc->refreshProjection();
                result["painted_count"] = json::Value(count);
            } else if (cmd == "draw_shapes") {
                ActiveDocGuard doc_guard = resolve_active_doc(k);
                Document *doc = doc_guard.get();
                if (!doc) return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("No active document")}});
                doc->waitForDone();
                Node *n = resolve_target_node(doc, params);
                if (!n) return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("Layer not found")}});
                int rx = params.get("region_x").as_int(0);
                int ry = params.get("region_y").as_int(0);
                int rw = params.get("region_width").as_int(doc->width());
                int rh = params.get("region_height").as_int(doc->height());
                if (rw <= 0 || rh <= 0) return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("Invalid region dimensions")}});

                QByteArray px = n->pixelData(rx, ry, rw, rh);
                if (px.size() < rw * rh * 4) {
                    return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("Layer color depth/model mismatch or empty pixelData")}});
                }
                QImage img(reinterpret_cast<uint8_t *>(const_cast<char *>(px.constData())), rw, rh, rw * 4, QImage::Format_ARGB32);
                QPainter painter;
                if (!painter.begin(&img)) {
                    return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("QPainter::begin failed")}});
                }
                painter.setRenderHint(QPainter::Antialiasing, true);
                painter.setRenderHint(QPainter::TextAntialiasing, true);

                int drawn = 0;
                const json::Value &shapes = params.get("shapes");
                if (shapes.is_array()) {
                    for (const auto &sh : shapes.a) {
                        std::string kind = sh.get("kind").as_string();
                        if (kind.empty()) kind = sh.get("type").as_string("rect");
                        double opacity = sh.get("opacity").as_double(1.0);
                        painter.setOpacity(opacity);
                        painter.setCompositionMode(composition_mode_from_name(sh.get("blend_mode").as_string("source_over")));

                        std::string stroke_str = sh.has("stroke_color") ? sh.get("stroke_color").as_string() : sh.get("stroke").as_string();
                        std::string fill_str = sh.has("fill_color") ? sh.get("fill_color").as_string() : sh.get("fill").as_string();

                        // Configure Pen
                        if (!stroke_str.empty()) {
                            QPen pen(parseColor(stroke_str));
                            pen.setWidthF(sh.get("stroke_width").as_double(2.0));
                            pen.setCapStyle(Qt::RoundCap);
                            pen.setJoinStyle(Qt::RoundJoin);
                            painter.setPen(pen);
                        } else {
                            painter.setPen(Qt::NoPen);
                        }

                        // Configure Brush (solid or gradient)
                        if (sh.has("gradient") && sh.get("gradient").is_object()) {
                            const auto &g = sh.get("gradient");
                            std::string gtype = g.get("type").as_string("linear");
                            const auto &stops = g.get("stops");
                            if (gtype == "radial") {
                                QRadialGradient rg(QPointF(g.get("cx").as_double(rw / 2.0) - rx, g.get("cy").as_double(rh / 2.0) - ry),
                                                   g.get("radius").as_double(std::min(rw, rh) / 2.0));
                                if (stops.is_array()) {
                                    for (const auto &st : stops.a) {
                                        rg.setColorAt(st.get("pos").as_double(0.0), parseColor(st.get("color").as_string("#000000")));
                                    }
                                }
                                painter.setBrush(QBrush(rg));
                            } else {
                                QLinearGradient lg(QPointF(g.get("x1").as_double(0) - rx, g.get("y1").as_double(0) - ry),
                                                   QPointF(g.get("x2").as_double(rw) - rx, g.get("y2").as_double(rh) - ry));
                                if (stops.is_array()) {
                                    for (const auto &st : stops.a) {
                                        lg.setColorAt(st.get("pos").as_double(0.0), parseColor(st.get("color").as_string("#000000")));
                                    }
                                }
                                painter.setBrush(QBrush(lg));
                            }
                        } else if (!fill_str.empty()) {
                            painter.setBrush(QBrush(parseColor(fill_str)));
                        } else {
                            painter.setBrush(Qt::NoBrush);
                        }

                        if (kind == "fill") {
                            QRectF full(0, 0, rw, rh);
                            if (sh.has("gradient")) {
                                painter.drawRects(&full, 1);
                            } else {
                                painter.fillRect(full, parseColor(fill_str.empty() ? "#ffffff" : fill_str));
                            }
                            ++drawn;
                        } else if (kind == "rect") {
                            QRectF r(sh.get("x").as_double() - rx, sh.get("y").as_double() - ry, sh.get("width").as_double(), sh.get("height").as_double());
                            double rad = sh.get("radius").as_double(0.0);
                            if (rad > 0.0) painter.drawRoundedRect(r, rad, rad);
                            else painter.drawRects(&r, 1);
                            ++drawn;
                        } else if (kind == "ellipse" || kind == "circle") {
                            QRectF r(sh.get("x").as_double() - rx, sh.get("y").as_double() - ry, sh.get("width").as_double(), sh.get("height").as_double());
                            painter.drawEllipse(r);
                            ++drawn;
                        } else if (kind == "line") {
                            if (stroke_str.empty()) {
                                QPen pen(parseColor(sh.get("color").as_string("#000000")));
                                pen.setWidthF(sh.get("stroke_width").as_double(2.0));
                                pen.setCapStyle(Qt::RoundCap);
                                painter.setPen(pen);
                            }
                            QPointF pair[2] = {
                                QPointF(sh.get("x1").as_double() - rx, sh.get("y1").as_double() - ry),
                                QPointF(sh.get("x2").as_double() - rx, sh.get("y2").as_double() - ry)
                            };
                            painter.drawLines(pair, 1);
                            ++drawn;
                        } else if ((kind == "polygon" || kind == "polyline") && sh.get("points").is_array()) {
                            std::vector<QPointF> pts;
                            for (const auto &pt : sh.get("points").a) {
                                pts.emplace_back(pt.get("x").as_double() - rx, pt.get("y").as_double() - ry);
                            }
                            if (!pts.empty()) {
                                if (kind == "polygon") painter.drawPolygon(pts.data(), static_cast<int>(pts.size()));
                                else painter.drawPolyline(pts.data(), static_cast<int>(pts.size()));
                                ++drawn;
                            }
                        } else if (kind == "path") {
                            std::string d_str = sh.get("d").as_string();
                            if (!d_str.empty()) {
                                QPainterPath p;
                                if (sh.get("fill_rule").as_string() == "winding") p.setFillRule(Qt::WindingFill);
                                if (parse_svg_path_into(d_str, p, rx, ry)) {
                                    painter.drawPath(p);
                                    ++drawn;
                                }
                            }
                        } else if (kind == "text") {
                            QFont f(QString(sh.get("font_family").as_string("Sans Serif")), -1, -1, sh.get("italic").as_bool(false));
                            f.setPixelSize(sh.get("font_size").as_int(32));
                            if (sh.get("bold").as_bool(false)) f.setWeight(75);
                            painter.setFont(f);
                            std::string tcol = sh.get("color").as_string();
                            if (tcol.empty()) tcol = fill_str.empty() ? "#ffffff" : fill_str;
                            QPen tpen(parseColor(tcol));
                            painter.setPen(tpen);
                            int flags = 0;
                            std::string halign = sh.get("align").as_string("left");
                            if (halign == "center") flags |= Qt::AlignHCenter;
                            else if (halign == "right") flags |= Qt::AlignRight;
                            else flags |= Qt::AlignLeft;
                            std::string valign = sh.get("valign").as_string("top");
                            if (valign == "center" || valign == "middle") flags |= Qt::AlignVCenter;
                            else if (valign == "bottom") flags |= Qt::AlignBottom;
                            else flags |= Qt::AlignTop;
                            if (sh.get("word_wrap").as_bool(true)) flags |= Qt::TextWordWrap;
                            QRectF r(sh.get("x").as_double() - rx, sh.get("y").as_double() - ry,
                                     sh.get("width").as_double(rw), sh.get("height").as_double(rh));
                            painter.drawText(r, flags, QString(sh.get("text").as_string()));
                            ++drawn;
                        }
                    }
                }
                painter.end();
                n->setPixelData(px, rx, ry, rw, rh);
                maybe_refresh(doc);
                result["drawn_count"] = json::Value(drawn);
            } else if (cmd == "add_vector_svg") {
                ActiveDocGuard doc_guard = resolve_active_doc(k);
                Document *doc = doc_guard.get();
                if (!doc) return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("No active document")}});
                std::string svg = params.get("svg").as_string();
                if (svg.empty() || svg.find("<svg") == std::string::npos) {
                    return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("Invalid SVG: missing <svg> root")}});
                }
                doc->waitForDone();
                Node *n = resolve_target_node(doc, params);
                void *vl = n ? n->qt_metacast("VectorLayer") : nullptr;
                if (!vl) {
                    VectorLayer *new_vl = doc->createVectorLayer(QString(params.get("layer_name").as_string("Vector Layer")));
                    if (!new_vl) return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("Failed to create VectorLayer")}});
                    doc->rootNode()->addChildNode(new_vl, nullptr);
                    doc->setActiveNode(new_vl);
                    vl = new_vl;
                }
                QList<Shape *> shapes = static_cast<VectorLayer *>(vl)->addShapesFromSvg(QString(svg));
                doc->waitForDone();
                maybe_refresh(doc);
                result["shapes_added"] = json::Value(shapes.size());
            } else if (cmd == "apply_filter") {
                ActiveDocGuard doc_guard = resolve_active_doc(k);
                Document *doc = doc_guard.get();
                if (!doc) return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("No active document")}});
                Node *n = resolve_target_node(doc, params);
                if (!n) return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("Layer not found")}});
                std::string fname = params.get("filter_name").as_string();
                Filter *f = k->filter(QString(fname));
                if (!f) return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("Filter not found: " + fname)}});
                InfoObject *cfg = f->configuration();
                const json::Value &fparams = params.get("config");
                if (cfg && fparams.is_object()) {
                    for (const auto &kv : fparams.o) {
                        if (kv.second.is_bool()) cfg->setProperty(QString(kv.first), QVariant(kv.second.as_bool()));
                        else if (kv.second.is_number()) cfg->setProperty(QString(kv.first), QVariant(kv.second.as_double()));
                        else if (kv.second.is_string()) cfg->setProperty(QString(kv.first), QVariant(QString(kv.second.as_string())));
                    }
                    f->setConfiguration(cfg);
                }
                bool ok = f->apply(n, params.get("x").as_int(0), params.get("y").as_int(0),
                                   params.get("width").as_int(doc->width()), params.get("height").as_int(doc->height()));
                doc->refreshProjection();
                result["applied"] = json::Value(ok);
            } else if (cmd == "manage_selection") {
                ActiveDocGuard doc_guard = resolve_active_doc(k);
                Document *doc = doc_guard.get();
                if (!doc) return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("No active document")}});
                std::string op = params.get("operation").as_string("select_rect");
                Selection *sel = doc->selection();
                if (!sel) {
                    sel = new Selection();
                    doc->setSelection(sel);
                }
                if (op == "select_rect") sel->select(params.get("x").as_int(0), params.get("y").as_int(0), params.get("width").as_int(100), params.get("height").as_int(100), params.get("value").as_int(255));
                else if (op == "select_all") sel->selectAll(doc->activeNode(), params.get("value").as_int(255));
                else if (op == "clear") sel->clear();
                else if (op == "invert") sel->invert();
                else if (op == "feather") sel->feather(params.get("radius").as_int(5));
                else if (op == "grow") sel->grow(params.get("x_radius").as_int(2), params.get("y_radius").as_int(2));
                else if (op == "shrink") sel->shrink(params.get("x_radius").as_int(2), params.get("y_radius").as_int(2), false);
                else if (op == "smooth") sel->smooth();
                else if (op == "cut" && doc->activeNode()) sel->cut(doc->activeNode());
                else if (op == "copy" && doc->activeNode()) sel->copy(doc->activeNode());
                else if (op == "paste" && doc->activeNode()) sel->paste(doc->activeNode(), params.get("x").as_int(0), params.get("y").as_int(0));
                doc->setSelection(sel);
                doc->refreshProjection();
                result["selection"] = json::Object{
                    {"x", json::Value(sel->x())}, {"y", json::Value(sel->y())},
                    {"width", json::Value(sel->width())}, {"height", json::Value(sel->height())}
                };
            } else if (cmd == "list_resources") {
                std::string rtype = params.get("resource_type").as_string("filter");
                std::string query = params.get("query").as_string();
                json::Array items;
                if (rtype == "filter") {
                    QList<QString> fl = k->filters();
                    for (int i = 0; i < fl.size(); ++i) {
                        QString qs;
                        qs.d = reinterpret_cast<QArrayData *>(fl.raw_at(i));
                        if (qs.d && qs.d->ref > 0) __atomic_add_fetch(&qs.d->ref, 1, __ATOMIC_RELAXED);
                        std::string s = qs.toStd();
                        if (query.empty() || s.find(query) != std::string::npos) items.push_back(json::Value(s));
                    }
                } else if (rtype == "action") {
                    QList<QAction *> acts = k->actions();
                    for (int i = 0; i < acts.size(); ++i) {
                        QAction *a = acts.at(i);
                        if (!a) continue;
                        std::string s = a->objectName().toStd();
                        if (query.empty() || s.find(query) != std::string::npos) items.push_back(json::Value(s));
                    }
                } else {
                    QJSEngine eng;
                    QJSValue glob = eng.globalObject();
                    QQmlEngine::setObjectOwnership(k, QQmlEngine::CppOwnership);
                    glob.setProperty(QString("Krita"), eng.newQObject(k));
                    glob.setProperty(QString("rtype"), eng.evaluate(QString(json::dump(json::Value(rtype)))));
                    glob.setProperty(QString("qstr"), eng.evaluate(QString(json::dump(json::Value(query)))));
                    QJSValue res = eng.evaluate(QString(
                        "(function(){ var m = Krita.resources(rtype); var out = []; var ql = qstr.toLowerCase(); "
                        "for(var key in m){ if(!ql || key.toLowerCase().indexOf(ql)>=0) out.push(key); } "
                        "return JSON.stringify(out); })()"
                    ));
                    json::Value parsed;
                    if (!res.isError() && json::parse(res.toString().toStd(), parsed) && parsed.is_array()) {
                        items = std::move(parsed.a);
                    }
                }
                result["items"] = json::Value(std::move(items));
            } else if (cmd == "control_ui_and_view" || cmd == "trigger_action" || cmd == "set_canvas_view" || cmd == "set_smartphone_ui") {
                if (params.has("action_id")) trigger_krita_action(params.get("action_id").as_string());
                if (params.has("foreground_service")) {
                    set_android_foreground_service(params.get("foreground_service").as_bool(true), 9876);
                }
                if (params.get("request_battery_exemption").as_bool(false)) {
                    result["battery_exemption_requested"] = json::Value(request_android_battery_exemption());
                }
                if (params.has("message")) show_toast(params.get("message").as_string());
                if (params.get("apply_phone_layout").as_bool(false) && main_win_) apply_smartphone_layout(main_win_);
                if (params.has("phone_scale")) {
                    double sc = params.get("phone_scale").as_double(1.55);
                    if (sc >= 0.75 && sc <= 4.0) {
                        g_phone_scale = sc;
                        if (QScreen *scr = QGuiApplication::primaryScreen()) {
                            QHighDpiScaling::setScreenFactor(scr, sc);
                        }
                        FILE *f = std::fopen("/sdcard/Android/data/org.krita/files/krita_phone_scale.txt", "w");
                        if (f) {
                            fprintf(f, "%.2f\n", sc);
                            std::fclose(f);
                        }
                    }
                }
                if (k->activeWindow()) {
                    View *v = k->activeWindow()->activeView();
                    if (is_view_valid(v)) {
                        Canvas *c = v->canvas();
                        if (params.has("zoom_level")) c->setZoomLevel(params.get("zoom_level").as_double(1.0));
                        if (params.get("reset_zoom").as_bool(false)) c->resetZoom();
                        if (params.has("rotation")) c->setRotation(params.get("rotation").as_double(0.0));
                        if (params.has("mirror")) c->setMirror(params.get("mirror").as_bool(false));
                        if (params.has("wrap_around")) c->setWrapAroundMode(params.get("wrap_around").as_bool(false));
                        result["zoom_level"] = json::Value(c->zoomLevel());
                        result["rotation"] = json::Value(c->rotation());
                    }
                }
                result["ok"] = json::Value(true);
            } else if (cmd == "get_canvas_screenshot") {
                std::string target = params.get("target").as_string("canvas");
                int max_dim = params.get("max_dimension").as_int(1024);
                std::string out_path = params.get("output_path").as_string("/data/user/0/com.agy/files/.gemini/krita_screenshot.png");
                std::string fmt = params.get("format").as_string("png");
                bool is_jpg = (fmt == "jpeg" || fmt == "jpg" || fmt == "JPEG" || fmt == "JPG");
                const char *qt_fmt = is_jpg ? "JPEG" : "PNG";
                int quality = params.get("quality").as_int(is_jpg ? 85 : -1);

                QImage img;
                if (target == "window" && main_win_ && can_attach_view_now()) {
                    QPixmap pm = main_win_->grab();
                    img = pm.toImage();
                } else {
                    if (target == "window") result["fallback_target"] = json::Value("canvas");
                    ActiveDocGuard doc_guard = resolve_active_doc(k);
                    Document *doc = doc_guard.get();
                    if (!doc) return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("No active document")}});
                    doc->waitForDone();
                    img = doc->projection(0, 0, doc->width(), doc->height());
                }
                if (max_dim > 0) {
                    img = img.scaled(QSize(max_dim, max_dim), Qt::KeepAspectRatio, Qt::SmoothTransformation);
                }
                QByteArray img_bytes;
                QBuffer buf(&img_bytes);
                buf.open(QIODevice::WriteOnly);
                img.save(&buf, qt_fmt, quality);
                buf.close();

                QByteArray b64 = img_bytes.toBase64();
                result["file_path"] = json::Value(out_path);
                result["mime_type"] = json::Value(is_jpg ? "image/jpeg" : "image/png");
                result["image_base64"] = json::Value(std::string(b64.constData(), static_cast<size_t>(b64.size())));
                result["bytes"] = json::Value(img_bytes.size());
            } else if (cmd == "batch_commands") {
                const json::Value &cmds = params.get("commands");
                if (!cmds.is_array()) {
                    return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("'commands' must be an array")}});
                }
                bool refresh_once = params.get("refresh_once").as_bool(true);
                bool continue_on_error = params.get("continue_on_error").as_bool(false);
                json::Array results_arr;
                int ok_count = 0;
                for (const auto &item : cmds.a) {
                    std::string sub_raw = json::dump(item);
                    std::string sub_resp_str = dispatch_command(sub_raw, refresh_once);
                    json::Value sub_resp;
                    if (json::parse(sub_resp_str, sub_resp)) {
                        results_arr.push_back(sub_resp);
                        if (sub_resp.get("status").as_string() == "success") {
                            ++ok_count;
                        } else if (!continue_on_error) {
                            result["results"] = json::Value(std::move(results_arr));
                            result["completed_count"] = json::Value(ok_count);
                            result["stopped_on_error"] = json::Value(true);
                            if (refresh_once) {
                                ActiveDocGuard dg = resolve_active_doc(k);
                                if (dg) dg.get()->refreshProjection();
                            }
                            return json::dump(json::Object{
                                {"status", json::Value("error")},
                                {"error", json::Value(sub_resp.get("error").as_string("Sub-command failed"))},
                                {"result", json::Value(std::move(result))}
                            });
                        }
                    }
                }
                if (refresh_once) {
                    ActiveDocGuard dg = resolve_active_doc(k);
                    if (dg) dg.get()->refreshProjection();
                }
                result["results"] = json::Value(std::move(results_arr));
                result["completed_count"] = json::Value(ok_count);
            } else if (cmd == "execute_krita_code") {
                std::string code = params.get("code").as_string();
                if (code.empty()) return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("Missing code")}});
                std::string js_out;
                bool js_err = false;
                {
                    ActiveDocGuard doc_guard = resolve_active_doc(k);
                    QJSEngine eng;
                    QJSValue glob = eng.globalObject();
                    QQmlEngine::setObjectOwnership(k, QQmlEngine::CppOwnership);
                    glob.setProperty(QString("Krita"), eng.newQObject(k));
                    if (Document *doc = doc_guard.get()) {
                        QQmlEngine::setObjectOwnership(doc, QQmlEngine::CppOwnership);
                        glob.setProperty(QString("activeDocument"), eng.newQObject(doc));
                        if (Node *an = doc->activeNode()) {
                            QQmlEngine::setObjectOwnership(an, QQmlEngine::CppOwnership);
                            glob.setProperty(QString("activeNode"), eng.newQObject(an));
                        }
                    }
                    if (Window *win = k->activeWindow()) {
                        QQmlEngine::setObjectOwnership(win, QQmlEngine::CppOwnership);
                        glob.setProperty(QString("activeWindow"), eng.newQObject(win));
                        View *v = win->activeView();
                        if (is_view_valid(v)) {
                            QQmlEngine::setObjectOwnership(v, QQmlEngine::CppOwnership);
                            glob.setProperty(QString("activeView"), eng.newQObject(v));
                            if (Canvas *c = v->canvas()) {
                                QQmlEngine::setObjectOwnership(c, QQmlEngine::CppOwnership);
                                glob.setProperty(QString("activeCanvas"), eng.newQObject(c));
                            }
                        }
                    }
                    QJSValue res = eng.evaluate(QString(code));
                    js_err = res.isError();
                    js_out = res.toString().toStd();
                }
                prune_dead_docs();
                if (js_err) {
                    return json::dump(json::Object{
                        {"status", json::Value("error")},
                        {"error", json::Value(js_out)}
                    });
                }
                ActiveDocGuard post_doc = resolve_active_doc(k);
                if (post_doc) post_doc.get()->refreshProjection();
                result["result"] = json::Value(js_out);
            } else {
                return json::dump(json::Object{
                    {"status", json::Value("error")},
                    {"error", json::Value("Unknown command: " + cmd)}
                });
            }
        } catch (...) {
            return json::dump(json::Object{{"status", json::Value("error")}, {"error", json::Value("C++ exception")}});
        }

        return json::dump(json::Object{
            {"status", json::Value("success")},
            {"result", json::Value(std::move(result))}
        });
    }

public:
    KritaPhoneMcpBridge() : QObject(nullptr) {}

    void start_polling() {
        timer_id_ = startTimer(500);
        try_init_ui();
    }

    bool eventFilter(QObject *watched, QEvent *event) override {
        if (!watched || !event) return false;
        int et = static_cast<int>(event->t);

        if (et == QEvent::MouseButtonRelease) {
            if (watched == btn_dockers_) { trigger_krita_action("view_toggledockers"); return true; }
            if (watched == btn_canvas_) { trigger_krita_action("view_show_canvas_only"); return true; }
            if (watched == btn_layout_) { apply_smartphone_layout(main_win_); return true; }
            if (watched == btn_undo_) { trigger_krita_action("edit_undo"); return true; }
            if (watched == btn_redo_) { trigger_krita_action("edit_redo"); return true; }
            if (watched == btn_zoom_) {
                Krita *k = Krita::instance();
                if (k && k->activeWindow() && k->activeWindow()->activeView() && k->activeWindow()->activeView()->canvas()) {
                    k->activeWindow()->activeView()->canvas()->resetZoom();
                }
                return true;
            }
            if (watched == btn_save_) { trigger_krita_action("file_save"); return true; }
            if (watched == btn_mcp_) {
                bool fgs_live = is_android_foreground_service_running();
                if (!fgs_live) fgs_live = set_android_foreground_service(true, 9876);
                btn_mcp_->setStyleSheet(QString(
                    fgs_live
                        ? "QToolButton { background: #1f4d36; color: #d1fae5; border: 1px solid #34d399; border-radius: 5px; padding: 5px 9px; min-height: 26px; font-size: 11px; }"
                        : "QToolButton { background: #6e3b12; color: #fef3c7; border: 1px solid #f59e0b; border-radius: 5px; padding: 5px 9px; min-height: 26px; font-size: 11px; }"
                ));
                bool wl_held = is_android_wakelock_held();
                bool batt_ok = is_android_battery_opt_ignored();
                char msg[160];
                snprintf(msg, sizeof(msg), "Krita MCP 127.0.0.1:9876 | FGS %s | WL %s | Doze %s | Reqs %llu",
                         fgs_live ? "ON" : "OFF",
                         wl_held ? "ON" : "OFF",
                         batt_ok ? "OK" : "OPT",
                         static_cast<unsigned long long>(g_total_requests.load()));
                show_toast(msg);
                return true;
            }
        } else if (et == QEvent::Show) {
            if (watched->inherits("QDialog")) {
                clamp_dialog_to_screen(static_cast<QWidget *>(watched));
            }
        } else if (et == QEvent::ApplicationStateChange) {
            if (QGuiApplication::applicationState() == Qt::ApplicationActive) {
                if (!pending_view_docs_.empty()) {
                    schedule_idle_maintenance(350);
                }
            } else {
                if (attach_timer_id_ != 0 && !pending_layout_update_ && pending_view_docs_.empty()) {
                    killTimer(attach_timer_id_);
                    attach_timer_id_ = 0;
                }
            }
        } else if (et == QEvent::Resize && watched == main_win_) {
            QRect fg = main_win_->frameGeometry();
            bool portrait = fg.height() >= fg.width();
            if (portrait != last_portrait_) {
                if (dispatching_) {
                    pending_layout_update_ = true;
                    if (attach_timer_id_ == 0) attach_timer_id_ = startTimer(250);
                } else {
                    apply_smartphone_layout(main_win_);
                }
            }
        }
        return false;
    }

    void timerEvent(QTimerEvent *e) override {
        if (!e) return;
        if (e->timerId() == timer_id_) {
            try_init_ui();
        } else if (e->timerId() == attach_timer_id_) {
            if (dispatching_ || g_in_flight_requests.load() > 0 || !deferred_queue_.empty()) {
                return;
            }
            if (pending_layout_update_ && main_win_) {
                pending_layout_update_ = false;
                QRect fg = main_win_->frameGeometry();
                bool portrait = fg.height() >= fg.width();
                if (portrait != last_portrait_) {
                    apply_smartphone_layout(main_win_);
                }
            }
            if (!pending_view_docs_.empty()) {
                if (can_attach_view_now()) {
                    int64_t cur_unlock = call_fgs_long("getLastUnlockMs");
                    if (cur_unlock != 0 && cur_unlock != last_seen_unlock_ms_) {
                        last_seen_unlock_ms_ = cur_unlock;
                        schedule_idle_maintenance(350);
                        return;
                    }
                    attach_one_pending_view();
                } else {
                    schedule_idle_maintenance(1000);
                    return;
                }
            }
            if (pending_view_docs_.empty() && !pending_layout_update_) {
                killTimer(attach_timer_id_);
                attach_timer_id_ = 0;
            }
        }
    }

    void process_request(const std::shared_ptr<McpRequest> &req) {
        if (!req || req->cancelled.load()) return;

        dispatching_ = true;
        g_in_flight_requests.fetch_add(1);
        g_total_requests.fetch_add(1);
        touch_android_wakelock(600000);
        std::string resp = dispatch_command(req->req_json);
        prune_dead_docs();
        g_in_flight_requests.fetch_sub(1);
        dispatching_ = false;

        pthread_mutex_lock(&req->mu);
        req->resp_json = std::move(resp);
        req->done = true;
        pthread_cond_signal(&req->cv);
        pthread_mutex_unlock(&req->mu);

        if (!deferred_queue_.empty()) {
            QCoreApplication::postEvent(this, new QEvent(kDrainQueueEventType));
        }
        if (!pending_view_docs_.empty() || pending_layout_update_) {
            if (attach_timer_id_ == 0) {
                attach_timer_id_ = startTimer(can_attach_view_now() ? 350 : 1000);
            }
        }
    }

    void customEvent(QEvent *e) override {
        if (!e) return;
        int et = static_cast<int>(e->t);
        if (et == static_cast<int>(kInitEventType)) {
            start_polling();
        } else if (et == static_cast<int>(kMcpEventType)) {
            McpEvent *me = static_cast<McpEvent *>(e);
            if (!me->req) return;
            if (dispatching_) {
                deferred_queue_.push_back(me->req);
                return;
            }
            process_request(me->req);
        } else if (et == static_cast<int>(kDrainQueueEventType)) {
            if (!dispatching_ && !deferred_queue_.empty()) {
                std::shared_ptr<McpRequest> req = std::move(deferred_queue_.front());
                deferred_queue_.pop_front();
                process_request(req);
            }
        }
    }
};

static std::atomic<KritaPhoneMcpBridge *> g_bridge{nullptr};
static KisMainWindow *g_last_main_win = nullptr;

static void *ui_init_thread(void *) {
    int wait_ticks = 0;
    while (true) {
        if (KisPart::exists() && KisPart::instance()) {
            KisMainWindow *mw = KisPart::instance()->currentMainwindow();
            if (mw && QCoreApplication::instance()) {
                if (!g_bridge.load()) {
                    LOGI("Found KisMainWindow=%p, attaching KritaPhoneMcpBridge to main thread", mw);
                    auto *br = new KritaPhoneMcpBridge();
                    br->moveToThread(mw->thread());
                    g_last_main_win = mw;
                    g_bridge.store(br);
                    QCoreApplication::postEvent(br, new QEvent(kInitEventType));
                } else if (mw != g_last_main_win) {
                    LOGI("Detected new KisMainWindow=%p, re-initializing UI", mw);
                    g_last_main_win = mw;
                    QCoreApplication::postEvent(g_bridge.load(), new QEvent(kInitEventType));
                }
                usleep(3000000);
                continue;
            }
        }
        ++wait_ticks;
        if (wait_ticks >= 3 && (wait_ticks % 2) == 0) {
            kickstart_qt_if_locked();
        }
        usleep(200000);
    }
    return nullptr;
}

static bool send_all(int cfd, const std::string &data) {
    size_t sent = 0;
    while (sent < data.size()) {
        ssize_t w = send(cfd, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
        if (w <= 0) {
            if (w < 0 && errno == EINTR) continue;
            return false;
        }
        sent += static_cast<size_t>(w);
    }
    return true;
}

static void *handle_client_thread(void *arg) {
    int cfd = static_cast<int>(reinterpret_cast<intptr_t>(arg));
    struct timeval tv{60, 0};
    setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(cfd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    std::string buf;
    char tmp[8192];
    static constexpr size_t kMaxFrameBytes = 32 * 1024 * 1024;

    while (true) {
        ssize_t n = recv(cfd, tmp, sizeof(tmp), 0);
        if (n < 0 && errno == EINTR) continue;
        bool eof = (n <= 0);
        if (n > 0) {
            if (buf.size() + static_cast<size_t>(n) > kMaxFrameBytes) {
                send_all(cfd, "{\"status\":\"error\",\"error\":\"Request exceeds 32MB limit\"}\n");
                break;
            }
            buf.append(tmp, static_cast<size_t>(n));
        }

        while (true) {
            size_t nl = buf.find('\n');
            std::string line;
            if (nl != std::string::npos) {
                line = buf.substr(0, nl);
                buf.erase(0, nl + 1);
            } else if (eof && !buf.empty()) {
                line = std::move(buf);
                buf.clear();
            } else {
                break;
            }
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;

            touch_android_wakelock(600000);

            json::Value probe;
            std::string cmd_name;
            int timeout_ms = 45000;
            if (json::parse(line, probe) && probe.is_object()) {
                cmd_name = probe.get("command").as_string();
                if (cmd_name.empty()) cmd_name = probe.get("type").as_string();
                if (probe.has("timeout_ms")) {
                    timeout_ms = std::max(100, std::min(180000, probe.get("timeout_ms").as_int(45000)));
                }
            }

            std::string resp;
            KritaPhoneMcpBridge *br = g_bridge.load();
            if (cmd_name == "ping") {
                // Instant lock-free ping on TCP thread (<1ms), never blocked by Qt main thread
                resp = json::dump(json::Object{
                    {"status", json::Value("success")},
                    {"result", json::Object{
                        {"ui_ready", json::Value(g_ui_ready.load())},
                        {"mcp_port", json::Value(9876)},
                        {"foreground_service_active", json::Value(g_fgs_active.load())},
                        {"in_flight_requests", json::Value(g_in_flight_requests.load())},
                        {"total_requests", json::Value(static_cast<double>(g_total_requests.load()))}
                    }}
                });
            } else if (!QCoreApplication::instance() || !br) {
                resp = json::dump(json::Object{
                    {"status", json::Value("error")},
                    {"error", json::Value("Krita Qt application still starting")}
                });
            } else {
                auto req = std::make_shared<McpRequest>();
                req->req_json = std::move(line);
                req->timeout_ms = timeout_ms;
                QCoreApplication::postEvent(br, new McpEvent(req));

                struct timespec ts;
                clock_gettime(CLOCK_MONOTONIC, &ts);
                int64_t total_ns = static_cast<int64_t>(ts.tv_nsec) + static_cast<int64_t>(timeout_ms) * 1000000LL;
                ts.tv_sec += static_cast<time_t>(total_ns / 1000000000LL);
                ts.tv_nsec = static_cast<long>(total_ns % 1000000000LL);

                pthread_mutex_lock(&req->mu);
                int rc = 0;
                while (!req->done && rc != ETIMEDOUT) {
                    rc = pthread_cond_timedwait(&req->cv, &req->mu, &ts);
                }
                if (req->done) {
                    resp = std::move(req->resp_json);
                } else {
                    req->cancelled.store(true);
                    char errbuf[128];
                    snprintf(errbuf, sizeof(errbuf), "Timed out waiting for Krita main thread (%dms)", timeout_ms);
                    resp = json::dump(json::Object{
                        {"status", json::Value("error")},
                        {"error", json::Value(errbuf)}
                    });
                }
                pthread_mutex_unlock(&req->mu);
            }

            resp.push_back('\n');
            if (!send_all(cfd, resp)) {
                close(cfd);
                return nullptr;
            }
        }
        if (eof) break;
    }
    close(cfd);
    return nullptr;
}

static void *mcp_server_thread(void *) {
    signal(SIGPIPE, SIG_IGN);

    // Always start UI init watcher first so Smartphone UI & QuickBar initialize even if socket bind retries
    pthread_t ui_th;
    if (pthread_create(&ui_th, nullptr, ui_init_thread, nullptr) == 0) {
        pthread_detach(ui_th);
    }

    int sfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sfd < 0) {
        LOGE("socket() failed: %d", errno);
        return nullptr;
    }
    int opt = 1;
    setsockopt(sfd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));
#ifdef SO_REUSEPORT
    setsockopt(sfd, SOL_SOCKET, SO_REUSEPORT, &opt, sizeof(opt));
#endif

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(9876);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    bool bound = false;
    for (int attempt = 0; attempt < 60; ++attempt) {
        if (bind(sfd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == 0) {
            bound = true;
            break;
        }
        LOGE("bind 127.0.0.1:9876 attempt %d failed (errno=%d), retrying...", attempt + 1, errno);
        usleep(500000);
    }
    if (!bound || listen(sfd, 32) < 0) {
        LOGE("bind/listen on 127.0.0.1:9876 failed permanently (errno=%d)", errno);
        close(sfd);
        return nullptr;
    }
    LOGI("Krita MCP TCP server listening on 127.0.0.1:9876");

    while (true) {
        int cfd = accept(sfd, nullptr, nullptr);
        if (cfd < 0) {
            if (errno == EINTR) continue;
            usleep(50000);
            continue;
        }
        pthread_t ct;
        if (pthread_create(&ct, nullptr, handle_client_thread, reinterpret_cast<void *>(static_cast<intptr_t>(cfd))) == 0) {
            pthread_detach(ct);
        } else {
            close(cfd);
        }
    }
    return nullptr;
}

__attribute__((constructor))
static void krita_phone_mcp_init() {
    std::string scale_str = read_scale_config();
    setenv("QT_SCALE_FACTOR_ROUNDING_POLICY", "PassThrough", 1);
    setenv("QT_SCREEN_SCALE_FACTORS", scale_str.c_str(), 1);
    setenv("QT_BLOCK_EVENT_LOOPS_WHEN_SUSPENDED", "0", 1);
    LOGI("Configured smartphone scaling: QT_SCREEN_SCALE_FACTORS=%s (PassThrough, bg_loop=1)", scale_str.c_str());

    pthread_t th;
    if (pthread_create(&th, nullptr, mcp_server_thread, nullptr) == 0) {
        pthread_detach(th);
    }
}
