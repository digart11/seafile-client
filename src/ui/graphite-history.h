#ifndef SEAFILE_GRAPHITE_HISTORY_H
#define SEAFILE_GRAPHITE_HISTORY_H

#include <QtWidgets>
#include "graphite-appearance.h"
#include "dashboard-typography.h"

// Shared by the dashboard, detail dialog and isolated Graphite preview.
// No network, native shell icon requests or filesystem access while painting.
namespace GraphiteHistory {

// Compact rows gain 3 px within each pair of lines and 2 px between pairs.
constexpr int RowHeight = 42;
constexpr int CompactLineOffset = 19;
constexpr int DetailHeight = 54;
constexpr int IssueHeight = 74;
enum Role { LibraryRole = Qt::UserRole + 1, SizeRole, TimeRole, OperationRole, FolderRole, ReasonRole };

inline QString operationLabel(const QString& op)
{
    if (op == "upload") return QObject::tr("Uploaded");
    if (op == "download") return QObject::tr("Downloaded");
    if (op == "create") return QObject::tr("Created");
    if (op == "recover") return QObject::tr("Restored");
    if (op == "edit") return QObject::tr("Modified");
    if (op == "rename") return QObject::tr("Renamed");
    if (op == "move") return QObject::tr("Moved");
    if (op == "delete") return QObject::tr("Deleted");
    if (op == "conflict") return QObject::tr("Conflicted");
    if (op == "failed") return QObject::tr("Failed");
    if (op == "synced") return QObject::tr("Sync event");
    return QObject::tr("Activity");
}

inline QColor baseOperationColor(const QString& op)
{
    if (op == "create" || op == "recover" || op == "upload" || op == "synced")
        return QColor("#89e2cc");
    if (op == "edit") return QColor("#eac185");
    if (op == "download") return QColor("#93b9fa");
    if (op == "delete" || op == "failed") return QColor("#ff928b");
    if (op == "conflict") return QColor("#f4bc75");
    if (op == "move" || op == "rename") return QColor("#c2a9ff");
    return QColor("#b7bbc6");
}

inline QColor operationColor(const QString& op)
{
    return GraphiteAppearance::color(baseOperationColor(op));
}

inline QString relativeTime(qint64 timestamp, qint64 now = QDateTime::currentSecsSinceEpoch())
{
    if (timestamp <= 0) return {};
    const qint64 age = now - timestamp;
    if (age >= 0) {
        if (age < 60) return QObject::tr("Just now");
        if (age < 3600) return QObject::tr("%1 min ago").arg(age / 60);
        if (age < 86400) return QObject::tr("%1 h ago").arg(age / 3600);
        if (age < 604800) return QObject::tr("%1 d ago").arg(age / 86400);
    }
    // Clock skew must not appear as a recent local completion.
    const QDateTime when = QDateTime::fromSecsSinceEpoch(timestamp);
    if (age < 0) return QLocale().toString(when, QLocale::ShortFormat);
    return QLocale().toString(when.date(), QLocale::ShortFormat);
}

enum class Kind { Document, Image, Video, Archive, Folder, Code };
inline Kind kind(const QString& name, bool folder)
{
    if (folder) return Kind::Folder;
    const QString suffix = name.section('.', -1).toLower();
    static const QSet<QString> pictures = {"png","jpg","jpeg","gif","bmp","heic","webp","svg","tif","tiff","avif","raw"};
    static const QSet<QString> media = {"mp4","mov","mkv","avi","webm","wmv","m4v","mpeg"};
    static const QSet<QString> archives = {"zip","rar","7z","tar","gz","bz2"};
    static const QSet<QString> code = {"c","cpp","h","cs","js","ts","html","css","json","py","rs","go","ps1"};
    if (pictures.contains(suffix)) return Kind::Image;
    if (media.contains(suffix)) return Kind::Video;
    if (archives.contains(suffix)) return Kind::Archive;
    if (code.contains(suffix)) return Kind::Code;
    return Kind::Document;
}

inline void drawIcon(QPainter *p, const QPoint& origin, Kind type, int side=30)
{
    QColor color("#fb9386");
    switch (type) {
    case Kind::Image: color = QColor("#8fc9ff"); break;
    case Kind::Video: color = QColor("#c2a9ff"); break;
    case Kind::Archive:
    case Kind::Folder: color = QColor("#f2bf75"); break;
    case Kind::Code: color = QColor("#89e2cc"); break;
    default: break;
    }
    p->save();
    p->setRenderHint(QPainter::Antialiasing);
    p->translate(origin);
    p->scale(side/25.,side/25.);
    color=GraphiteAppearance::color(color);
    QColor surface = color;
    surface.setAlpha(34);
    p->setBrush(surface);
    p->setPen(Qt::NoPen);
    p->drawRoundedRect(QRectF(0, 0, 25, 25), 6, 6);
    p->setPen(QPen(color, 1.25, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p->setBrush(Qt::NoBrush);
    switch (type) {
    case Kind::Image:
        p->drawRoundedRect(QRectF(6,6,13,13),1,1);
        p->drawPolyline(QPolygonF{{6,16},{10,12},{13,15},{15,13},{19,17}});
        p->drawEllipse(QPointF(15,9.5),0.85,0.85);
        break;
    case Kind::Video:
        p->drawRoundedRect(QRectF(6,8,9,9),1,1);
        p->drawPolyline(QPolygonF{{15,11},{19,9},{19,16},{15,14}});
        break;
    case Kind::Folder:
        p->drawPolygon(QPolygonF{{5,7},{11,7},{13,9},{20,9},{20,18},{5,18}});
        p->drawLine(5,11,20,11);
        break;
    case Kind::Archive:
        p->drawRect(QRectF(6,7,13,3));
        p->drawRect(QRectF(7,10,11,8));
        p->drawLine(11,13,14,13);
        break;
    case Kind::Code:
        p->drawPolyline(QPolygonF{{9,9},{5,13},{9,17}});
        p->drawPolyline(QPolygonF{{16,9},{20,13},{16,17}});
        p->drawLine(14,7,11,19);
        break;
    default:
        p->drawPolygon(QPolygonF{{7,5},{14,5},{18,9},{18,20},{7,20}});
        p->drawPolyline(QPolygonF{{14,5},{14,10},{18,10}});
        p->drawLine(10,13,15,13);
        p->drawLine(10,16,14,16);
    }
    p->restore();
}

// Operation is an independent text-and-symbol pair. Never derive it from
// a file extension, the actor or the current direction of network traffic.
inline void drawOperation(QPainter *p, QPoint origin, const QString& op, bool compact=false)
{
    p->save();
    p->translate(origin);
    if (compact) p->scale(.9,.9);
    p->setRenderHint(QPainter::Antialiasing);
    p->setPen(QPen(operationColor(op),1.55,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
    p->setBrush(Qt::NoBrush);
    if (op == "upload" || op == "download") {
        if (op == "download") { p->translate(0,16); p->scale(1,-1); }
        p->drawLine(8,2,8,11);
        p->drawPolyline(QPolygonF{{4,6},{8,2},{12,6}});
        p->drawLine(3,14,13,14);
    } else if (op == "edit") {
        p->drawPolygon(QPolygonF{{2,14},{3,10},{11,2},{14,5},{6,13}});
        p->drawLine(9,4,12,7);
    } else if (op == "create") {
        p->drawLine(8,3,8,13);
        p->drawLine(3,8,13,8);
    } else if (op == "recover") {
        p->drawArc(QRectF(2.5,2.5,11,11),-160*16,310*16);
        p->drawPolyline(QPolygonF{{2,2},{2,6},{6,6}});
    } else if (op == "move") {
        p->drawLine(2,8,14,8);
        p->drawPolyline(QPolygonF{{9,3},{14,8},{9,13}});
    } else if (op == "rename") {
        p->drawLine(7,2,11,2);
        p->drawLine(9,2,9,14);
        p->drawLine(7,14,11,14);
        p->drawPolyline(QPolygonF{{5,5},{2,5},{2,11},{5,11}});
        p->drawPolyline(QPolygonF{{12,5},{14,5},{14,11},{12,11}});
    } else if (op == "delete") {
        p->drawLine(2,4,14,4);
        p->drawLine(6,2,10,2);
        p->drawPolyline(QPolygonF{{4,4},{5,14},{11,14},{12,4}});
        p->drawLine(8,7,8,11);
    } else if (op == "synced") {
        p->drawPolyline(QPolygonF{{2,8},{6,12},{14,4}});
    } else if (op == "conflict") {
        p->drawPolygon(QPolygonF{{8,1.5},{15,14},{1,14}});
        p->drawLine(8,6,8,9);
        p->drawPoint(8,12);
    } else if (op == "failed") {
        p->drawEllipse(QRectF(2,2,12,12));
        p->drawLine(6,6,10,10);
        p->drawLine(10,6,6,10);
    } else {
        p->drawEllipse(QRectF(2,2,12,12));
        p->drawLine(8,5,8,8);
        p->drawLine(8,8,11,10);
    }
    p->restore();
}

inline QString byteSize(qint64 bytes)
{
    if (bytes < 0) return {};
    static const char *units[] = {"B","KB","MB","GB","TB","PB","EB"};
    int unit = 0;
    double amount = double(bytes);
    while (amount >= 1000.0 && unit < 6) { amount /= 1000.0; ++unit; }
    const int precision = unit && amount < 100.0 ? 1 : 0;
    if (amount >= 999.5 && unit < 6) return QStringLiteral("1 ") + units[unit+1];
    return QLocale().toString(amount,'f',precision) + " " + units[unit];
}

inline QString pathText(const QString& library, const QString& path)
{
    if (library.isEmpty()) return path;
    if (path.isEmpty()) return library;
    return library + (path.startsWith('/') ? QString() : QStringLiteral("/")) + path;
}

class ActivityDelegate final : public QStyledItemDelegate {
public:
    ActivityDelegate(QObject *parent, bool compact) : QStyledItemDelegate(parent), compact_(compact) {}
    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex& index) const override {
        if (compact_) return QSize(0,RowHeight);
        return QSize(0,index.data(ReasonRole).toString().isEmpty() ? DetailHeight : IssueHeight);
    }
    void paint(QPainter *p, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        p->save();
        p->setClipRect(option.rect);
        if (option.state & (QStyle::State_Selected | QStyle::State_MouseOver))
            p->fillRect(option.rect, QColor(160,180,205,28));
        const QRect r = option.rect.adjusted(1,0,-2,0);
        const QString name = index.data().toString();
        const int iconSide = compact_ ? 27 : 30;
        drawIcon(p, QPoint(r.left(), r.top() + (r.height()-iconSide)/2),
                 kind(name,index.data(FolderRole).toBool()),iconSide);
        const QString op = index.data(OperationRole).toString();
        const QString operation = operationLabel(op);
        const QString time = relativeTime(index.data(TimeRole).toLongLong());
        const QString size = index.data(SizeRole).toString();
        QFont body = option.font;
        body.setPixelSize(compact_ ? 13 : 15);
        body.setWeight(QFont::Medium);
        QFont detail = body;
        detail.setWeight(QFont::Normal);
        detail.setPixelSize(compact_ ? 11 : 13);
        if (compact_) detail = dashboardSecondaryFont(detail);
        const QFontMetrics detailMetrics(detail);
        const int left = r.left()+(compact_ ? 34 : 41);
        const int width = qMax(0, r.right()-left+1);
        const int timeWidth = qMin(width/3,detailMetrics.horizontalAdvance(time)+3);
        const int nameWidth = qMax(0,width-timeWidth-10);
        const QString reason = compact_ ? QString() : index.data(ReasonRole).toString();
        const int y = r.top() + (r.height() - (compact_ ? CompactLineOffset+18 : reason.isEmpty() ? 40 : 60))/2;
        p->setFont(body);
        p->setPen(GraphiteAppearance::color(QColor("#eeeef1")));
        p->drawText(QRect(left,y,nameWidth,compact_ ? 18 : 21),Qt::AlignVCenter,
                    QFontMetrics(body).elidedText(name,Qt::ElideMiddle,nameWidth));
        p->setFont(detail);
        p->setPen(GraphiteAppearance::color(QColor("#bec1cb")));
        p->drawText(QRect(r.right()-timeWidth+1,y,timeWidth,compact_ ? 18 : 21),Qt::AlignRight|Qt::AlignVCenter,
                    detailMetrics.elidedText(time,Qt::ElideRight,timeWidth));
        const int second = y+(compact_ ? CompactLineOffset : 21);
        const int sizeWidth = size.isEmpty() ? 0 : qMin(width/3,detailMetrics.horizontalAdvance(size)+3);
        const int right = r.right()+1 - (sizeWidth ? sizeWidth+10 : 0);
        const int opLeft = left+(compact_?18:20);
        const int opWidth = qMax(0,qMin(right-opLeft,detailMetrics.horizontalAdvance(operation)+3));
        drawOperation(p, QPoint(left,second+1),op,compact_);
        p->setPen(operationColor(op));
        p->drawText(QRect(opLeft,second,opWidth,18),Qt::AlignVCenter,
                    detailMetrics.elidedText(operation,Qt::ElideRight,opWidth));
        const int pathLeft = opLeft+opWidth+14;
        p->setPen(GraphiteAppearance::color(QColor("#b5b9c4")));
        const QString location = index.data(LibraryRole).toString();
        if (!location.isEmpty() && right-pathLeft >= 48) {
            p->fillRect(QRect(pathLeft-9,second+4,1,11),GraphiteAppearance::current().light()?QColor(29,53,79,80):QColor(225,234,245,55));
            p->drawText(QRect(pathLeft,second,right-pathLeft,18),Qt::AlignVCenter,
                        detailMetrics.elidedText(location,Qt::ElideMiddle,right-pathLeft));
        }
        if (sizeWidth) {
            p->drawText(QRect(r.right()-sizeWidth+1,second,sizeWidth,18),Qt::AlignRight|Qt::AlignVCenter,
                        detailMetrics.elidedText(size,Qt::ElideRight,sizeWidth));
        }
        if (!reason.isEmpty()) {
            p->setPen(GraphiteAppearance::color(QColor("#d3d6de")));
            p->drawText(QRect(left,second+20,width,18),Qt::AlignVCenter,
                        detailMetrics.elidedText(reason,Qt::ElideRight,width));
        }
        if (option.state & QStyle::State_HasFocus) {
            p->setPen(QPen(GraphiteAppearance::color(QColor("#89e2cc")),1,Qt::DotLine));
            p->drawRect(option.rect.adjusted(1,1,-2,-2));
        }
        p->restore();
    }
private:
    bool compact_;
};

inline void configureList(QListWidget *list, bool compact = true)
{
    list->setItemDelegate(new ActivityDelegate(list,compact));
    list->setMouseTracking(true);
    list->setUniformItemSizes(compact);
    list->setSelectionMode(QAbstractItemView::SingleSelection);
    list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    if (compact) {
        list->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list->setStyleSheet("QListWidget{background:transparent;border:0;outline:0;padding:0}");
    }
    list->setAccessibleName(QObject::tr("Server activity"));
}

inline QListWidgetItem *addRow(QListWidget *list, const QString& name, const QString& library,
                               const QString& operation, qint64 timestamp,
                               const QString& size = {}, bool folder = false,
                               const QString& path = {}, const QString& reason = {})
{
    auto *item = new QListWidgetItem(name,list);
    item->setData(LibraryRole,library);
    item->setData(SizeRole,size);
    item->setData(TimeRole,timestamp);
    item->setData(OperationRole,operation);
    item->setData(FolderRole,folder);
    if (!reason.isEmpty()) item->setData(ReasonRole,reason);
    QStringList fields{name,operationLabel(operation),library,
        QDateTime::fromSecsSinceEpoch(timestamp).toString(Qt::ISODate),size,reason};
    fields.removeAll(QString());
    const QString accessible = fields.join(", ");
    item->setData(Qt::AccessibleTextRole,accessible);
    const QString tooltip = pathText(library,path.isEmpty() ? name : path) + "\n" + accessible;
    item->setToolTip("<qt>" + tooltip.toHtmlEscaped().replace("\n","<br>") + "</qt>");
    return item;
}

} // namespace GraphiteHistory
#endif
