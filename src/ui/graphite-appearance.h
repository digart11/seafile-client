#pragma once

#include <QtCore>
#include <QColor>
#include <cmath>

// One desktop appearance per user. This module has no application, account,
// network, registry or filesystem dependencies until a caller passes a store.
namespace GraphiteAppearance {

enum Preset { Graphite, Carbon, Midnight, Forest, Frost, PresetCount };
enum Blur { Clear, Standard, Strong };
constexpr int MaxTransparency = 28;

struct Options {
    int preset = Graphite;
    QColor tint{"#1c1e24"};
    QColor accent{"#89e2cc"};
    int transparency = 18;
    int blur = Standard;
    bool glass = true;

    bool light() const { return preset == Frost; }
    bool operator==(const Options& b) const {
        return preset == b.preset && tint == b.tint && accent == b.accent &&
               transparency == b.transparency && blur == b.blur && glass == b.glass;
    }
};

inline Options defaults(int index)
{
    switch (index) {
    case Carbon:   return {Carbon,   "#101113", "#d5dbe6", 10, Strong, true};
    case Midnight: return {Midnight, "#101e38", "#95c5ff", 17, Standard, true};
    case Forest:   return {Forest,   "#10271f", "#8de6ae", 16, Standard, true};
    case Frost:    return {Frost,    "#eef4fb", "#006359", 13, Strong, true};
    default:       return {};
    }
}

inline bool validHex(const QString &value)
{
    static const QRegularExpression hex(QStringLiteral("^#[0-9a-fA-F]{6}$"));
    return value.size() == 7 && hex.match(value).hasMatch();
}

// Store one versioned value so Apply cannot leave half a preset installed.
// Legacy Graphite settings are read only. Preview never supplies a store.
inline Options read(QSettings &store)
{
    const auto obj = QJsonDocument::fromJson(store.value("Graphite/appearance-v1").toByteArray()).object();
    if (obj.isEmpty()) {
        Options legacy;
        legacy.glass = store.value("Graphite/glass",true).toBool();
        bool ok = false;
        const double opacity = store.value("Graphite/tint",.82).toDouble(&ok);
        if (ok && opacity >= .35 && opacity <= .90)
            legacy.transparency = qMin(MaxTransparency,qRound(100*(1-opacity)));
        return legacy;
    }
    Options opt = defaults(obj["preset"].toInt());
    if (validHex(obj["tint"].toString())) opt.tint = QColor(obj["tint"].toString());
    if (validHex(obj["accent"].toString())) opt.accent = QColor(obj["accent"].toString());
    const int level = obj["blur"].toInt(-1);
    if (level >= Clear && level <= Strong) opt.blur = level;
    const int transparency = obj["transparency"].toInt(-1);
    if (transparency >= 0 && transparency <= MaxTransparency) opt.transparency = transparency;
    opt.glass = obj["glass"].toBool(opt.glass);
    return opt;
}

inline bool save(QSettings &store, const Options &opt)
{
    if (!store.isWritable()) return false;
    const QJsonObject obj{{"preset",opt.preset},{"tint",opt.tint.name()},{"accent",opt.accent.name()},
                          {"transparency",opt.transparency},{"blur",opt.blur},{"glass",opt.glass}};
    store.setValue("Graphite/appearance-v1",QJsonDocument(obj).toJson(QJsonDocument::Compact));
    store.sync();
    return store.status() == QSettings::NoError;
}

inline QColor mix(QColor a, QColor b, int percent)
{
    auto channel = [percent](int x, int y){return (x*(100-percent)+y*percent+50)/100;};
    return QColor(channel(a.red(),b.red()),channel(a.green(),b.green()),channel(a.blue(),b.blue()));
}
inline double luminance(const QColor &c)
{
    auto linear=[](double channel){return channel<=.04045 ? channel/12.92 : std::pow((channel+.055)/1.055,2.4);};
    return .2126*linear(c.redF())+.7152*linear(c.greenF())+.0722*linear(c.blueF());
}
inline double contrast(const QColor &a, const QColor &b)
{
    const double x=luminance(a)+.05, y=luminance(b)+.05;
    return qMax(x,y)/qMin(x,y);
}

// Guard the light and dark text systems even with a custom tint, an extreme
// accent and a white or black desktop behind a translucent popup.
inline QColor tintColor(const Options &o)
{
    const auto limit = o.light() ? Qt::white : Qt::black;
    for (int step=0; step<=100; step+=2) {
        const QColor candidate=mix(o.tint,limit,step);
        if (o.light() ? luminance(candidate)>=.80 : luminance(candidate)<=.020) return candidate;
    }
    return limit;
}

inline QColor backdrop(const Options &o)
{
    return mix(tintColor(o),o.light() ? Qt::black : Qt::white,o.glass ? o.transparency : 0);
}

inline QColor readable(QColor fg, const QColor &bg, bool light)
{
    const QColor end = light ? Qt::black : Qt::white;
    for (int step=0; step<=100; step+=2) {
        const QColor c=mix(fg,end,step);
        if (contrast(c,bg)>=4.55) return c;
    }
    return end;
}

struct Palette {
    Options opt;
    QHash<QRgb,QColor> map;
    explicit Palette(const Options &o = {}) : opt(o)
    {
        if (o==Options{}) {
            // The small red activity label needs slightly more contrast over
            // a white desktop. Preserve all remaining approved Graphite colors.
            const QColor error("#ff928b");
            map.insert(error.rgb(),readable(error,backdrop(o),false));
            return;
        }
        const bool light=o.light();
        QColor bg=backdrop(o);
        const QColor dialogLimit(light ? "#c6d4e2" : "#454952");
        if (light ? luminance(bg)>luminance(dialogLimit) : luminance(bg)<luminance(dialogLimit))
            bg=dialogLimit;
        const QColor tint=tintColor(o);
        const QColor accent=readable(o.accent,bg,light);
        auto put=[this](std::initializer_list<int> keys, const QColor &c) {
            for (int key : keys) map.insert(QColor::fromRgb(key).rgb(),c);
        };
        auto ink=[&](std::initializer_list<int> keys,const QColor &frost) {
            for (int key : keys) put({key},readable(light?frost:QColor::fromRgb(key),bg,light));
        };
        auto surface=[&](std::initializer_list<int> keys, int white, const QColor &frost) {
            if (o.preset!=Graphite || o.tint!=Options{}.tint)
                put(keys, light ? frost : mix(tint, Qt::white, white));
        };

        surface({0x202228,0x20232a},2,"#f4f7fb");
        surface({0x191b20,0x11151b},0,"#ffffff");
        surface({0x24272d,0x26292f,0x23262d,0x282b32},6,"#e7eef6");
        surface({0x30333a,0x32353d,0x252e3a},10,"#e2eaf2");
        surface({0x41464e,0x46566b},17,"#d2dfec");
        surface({0x3f434c,0x3b3e46,0x364151,0x3b485a,0x474c55,0x494e58,0x51545b},20,"#a0afc1");
        surface({0x596b82,0x55667d,0x60758f,0x56657a,0x536277,0x62646a},30,"#66798d");
        if (o.preset!=Graphite || o.accent!=Options{}.accent || o.tint!=Options{}.tint) {
            put({0x33544f,0x35454c,0x43535a,0x335e56},mix(tint,accent,light?12:18));
            put({0x246859},mix(tint,accent,light?18:28));
        }
        ink({0xeeeef1,0xf1f2f5,0xf4f5f7,0xf2f3f6,0xe8edf5,0xffffff},"#152234");
        ink({0xb6bac5,0xb9bcc7,0xb9bdc9,0xb5b9c4,0xb7bbc6,0xb4b8c5,0xbdc2ce,0xbec1cb,0xbec1cc,
             0xc0c6d2,0xc0c6d1,0xc2c6d0,0xc6cbd6,0xc7cad3,0xc7d0de,0xd3d6de,0xa9bad0,0xafbdd0,
             0xbec3cf,0xaaaeba,0xa7b4c8,0x9facc0,0xc4cede},"#354b61");
        if (light) put({0x94969e,0x9196a0,0xa1a9b7,0x737d8c,0x7189a6,0x708299,0x62748b,0x8e9bad},"#566478");
        ink({0xff928b,0xff9e97,0xff8078,0xffaaa2,0xfb9386,0xed6060},"#971f35");
        ink({0xffb36d,0xffca87,0xffa342,0xffbb77,0xeeae5c,0xf4bc75,0xf2bf75,0xf1bc77,0xeac185,0xeda044},"#754100");
        ink({0x93b9fa,0x8fc9ff},"#144c91");
        ink({0xc2a9ff,0xc4b0fc,0xb9aef0},"#653992");
        ink({0x80daba,0x7ad694},"#00603d");
        put({0x89e2cc},accent);
        if (light) put({0x142627},Qt::white);
        if (light || o.accent!=Options{}.accent) {
            put({0xabf2e0,0xa1f2de},mix(accent,light?Qt::black:Qt::white,12));
            put({0x61cdb3},mix(accent,light?Qt::black:Qt::white,21));
            put({0xd2fff5,0xb3fce8},light?QColor("#122233"):QColor("#f4f9ff"));
        }
    }
    QColor resolve(const QColor &original) const { return map.value(original.rgb(),original); }
};

inline Palette &palette()
{
    static Palette active;
    return active;
}
inline const Options &current() { return palette().opt; }
inline QColor color(const QColor &original) { return palette().resolve(original); }
inline QString css(const QString &original)
{
    if (current()==Options{}) return original;
    static const QRegularExpression token(QStringLiteral("#[0-9a-fA-F]{6}\\b"));
    auto matches=token.globalMatch(original);
    QString out;
    out.reserve(original.size());
    qsizetype offset=0;
    // Substitute once per token. A new accent may itself equal another key.
    while (matches.hasNext()) {
        const auto m=matches.next();
        out+=original.mid(offset,m.capturedStart()-offset);
        out+=color(QColor(m.captured())).name();
        offset=m.capturedEnd();
    }
    out+=original.mid(offset);
    if (current().light()) {
        out.replace("rgba(255,255,255,", "rgba(29,53,79,");
        // The packaged check mark is dark ink. Keep a pale fill underneath.
        const QString buttonFill = color(QColor("#89e2cc")).name();
        out.replace("background: " + buttonFill + "; /* check */","background: #b4dfde;");
        out.replace("background:" + buttonFill + ";image:url(:/images/secondary-",
                    "background:#b4dfde;image:url(:/images/secondary-");
    }
    return out;
}
} // namespace GraphiteAppearance
