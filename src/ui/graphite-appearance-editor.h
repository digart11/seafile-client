#pragma once

#include <QtWidgets>
#include <functional>
#include "graphite-appearance.h"

namespace GraphiteAppearance {

// A procedural material sample works even when Windows refuses composition.
// The pattern is synthetic and never reads pixels from the user's desktop.
class Sample final : public QWidget {
public:
    Sample() { setFixedHeight(62); setAccessibleName(tr("Glass preview")); }
protected:
    void paintEvent(QPaintEvent *) override {
        const auto &opt=current();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QPainterPath clip;
        clip.addRoundedRect(rect(),9,9);
        p.setClipPath(clip);
        QLinearGradient g(0,0,width(),height());
        const auto smooth=opt.blur==Clear ? .001 : opt.blur==Standard ? .042 : .105;
        g.setColorAt(.28-smooth,QColor("#50709d"));
        g.setColorAt(.28+smooth,QColor("#f9d19e"));
        g.setColorAt(.65-smooth,QColor("#68cbb1"));
        g.setColorAt(.65+smooth,QColor("#353f71"));
        p.fillRect(rect(),g);
        QColor tint=tintColor(opt);
        tint.setAlphaF(opt.glass ? 1.-opt.transparency/100. : 1.);
        p.fillRect(rect().adjusted(44,0,0,0),tint);
        const QColor accent=color(QColor("#89e2cc"));
        p.setPen(QPen(accent,2.2,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));
        p.drawEllipse(QPointF(74,31),14,14);
        p.drawPolyline(QPolygonF{{68,31},{72,35},{80,27}});
        p.setPen(color(QColor("#eeeef1")));
        QFont title=font(); title.setPixelSize(16);title.setWeight(QFont::DemiBold);p.setFont(title);
        p.drawText(rect().adjusted(101,0,-12,0),Qt::AlignVCenter,tr("Glass preview"));
        p.setPen(Qt::NoPen);p.setBrush(accent);
        p.drawRoundedRect(QRect(width()-81,26,65,9),4,4);
    }
};

class Editor final : public QDialog {
    using Preview=std::function<QString(const Options&)>;
    using Save=std::function<bool(const Options&)>;
    Options draft_;
    Preview preview_;
    Save save_;
    QComboBox *preset_, *blur_;
    QLineEdit *tint_, *accent_;
    QSlider *transparency_;
    QCheckBox *glass_;
    QLabel *percent_, *description_;
    Sample *sample_;
    QPushButton *apply_;
    bool syncing_=false;

    QWidget *colorRow(QLineEdit **edit, const QString &name, const QStringList &colors)
    {
        auto *row=new QWidget;
        auto *layout=new QHBoxLayout(row);
        layout->setSpacing(5);
        layout->setContentsMargins(0,0,0,0);
        *edit=new QLineEdit;
        auto *field=*edit;
        field->setObjectName(name);
        field->setPlaceholderText("#RRGGBB");
        field->setMinimumWidth(96);
        field->setToolTip(tr("Enter a six-digit hex color, including #."));
        field->setMaxLength(7);
        layout->addWidget(field,1);
        connect(field,&QLineEdit::textChanged,this,[this]{ updatePreview(); });
        for (const auto &hex : colors) {
            auto *swatch=new QToolButton;
            swatch->setProperty("swatch",true);
            swatch->setFixedSize(29,30);
            swatch->setIconSize(QSize(19,19));
            swatch->setToolTip(hex);
            swatch->setAccessibleName(tr("Choose %1").arg(hex));
            QPixmap chip(38,38);chip.fill(Qt::transparent);
            QPainter p(&chip);p.setRenderHint(QPainter::Antialiasing);
            p.setPen(QPen(QColor(128,141,153,165),2));p.setBrush(QColor(hex));
            p.drawRoundedRect(QRectF(1,1,36,36),9,9);
            p.end();swatch->setIcon(QIcon(chip));
            connect(swatch,&QToolButton::clicked,field,[field,hex] {field->setText(hex);});
            layout->addWidget(swatch);
        }
        return row;
    }

    void load(const Options &opt)
    {
        syncing_=true;
        draft_=opt;
        preset_->setCurrentIndex(opt.preset);
        tint_->setText(opt.tint.name().toUpper());
        accent_->setText(opt.accent.name().toUpper());
        blur_->setCurrentIndex(opt.blur);
        glass_->setChecked(opt.glass);
        transparency_->setValue(opt.transparency);
        syncing_=false;
        updatePreview();
    }
    void updatePreview()
    {
        if (syncing_) return;
        bool valid=true;
        for(auto *edit:{tint_,accent_}) {
            const bool bad=!validHex(edit->text());
            if (edit->property("invalid").toBool()!=bad) {
                edit->setProperty("invalid",bad);
                edit->style()->unpolish(edit); edit->style()->polish(edit);
            }
            if(bad) valid=false;
        }
        apply_->setEnabled(valid);
        if(!valid) {
            description_->setText(tr("Use # and six hexadecimal digits for each color."));
            return;
        }
        draft_.tint=QColor(tint_->text());
        draft_.accent=QColor(accent_->text());
        draft_.glass=glass_->isChecked();
        draft_.transparency=transparency_->value();
        draft_.blur=blur_->currentIndex();
        percent_->setText(tr("%1%").arg(draft_.transparency));
        blur_->setEnabled(draft_.glass && draft_.transparency>0);
        transparency_->setEnabled(draft_.glass);
        const QString material=preview_(draft_);
        const auto resolved=color(QColor("#89e2cc"));
        const bool adapted=tintColor(draft_)!=draft_.tint || resolved!=draft_.accent;
        description_->setText(material+"\n"+(adapted
            ? tr("Adjusted for contrast · Tint %1 · Accent %2").arg(tintColor(draft_).name(),resolved.name())
            : tr("The sample uses a simulated background.")));
        sample_->update();
    }
public:
    Editor(QWidget *parent, Preview preview, Save save, bool offline)
        : QDialog(parent),preview_(std::move(preview)),save_(std::move(save))
    {
        setObjectName("appearanceEditor");
        setWindowTitle(tr("Appearance"));
        setWindowFlag(Qt::WindowContextHelpButtonHint,false);
        auto *layout=new QVBoxLayout(this);
        layout->setContentsMargins(20,17,20,18); layout->setSpacing(12);
        auto *heading=new QLabel(tr("Appearance"));heading->setObjectName("mTitle");
        layout->addWidget(heading);
        auto *lead=new QLabel(offline ? tr("Offline preview · Changes last for this session.")
                                    : tr("Preview changes here and in the tray. Apply to save."));
        lead->setProperty("muted",true);lead->setWordWrap(true);
        layout->addWidget(lead);
        sample_=new Sample;
        layout->addWidget(sample_);
        auto *form=new QGridLayout;
        form->setSpacing(10);form->setColumnStretch(1,1);
        layout->addLayout(form);
        auto field=[&](int row,const QString &title,QWidget *widget,QWidget *target=nullptr){
            auto *label=new QLabel(title);
            label->setBuddy(target?target:widget);
            (target?target:widget)->setAccessibleName(title);
            form->addWidget(label,row,0);
            form->addWidget(widget,row,1);
        };
        preset_=new QComboBox;
        preset_->setObjectName("appearancePreset");
        preset_->addItems({tr("Graphite Glass"),tr("Carbon Black"),tr("Midnight Blue"),tr("Forest"),tr("Light Frost")});
        field(0,tr("Preset"),preset_);
        auto *tints=colorRow(&tint_,"appearanceTint",{"#1C1E24","#101113","#101E38","#10271F","#EEF4FB"});
        field(1,tr("Glass tint"),tints,tint_);
        auto *accents=colorRow(&accent_,"appearanceAccent",{"#89E2CC","#95C5FF","#BCABFF","#F5BA79","#ED98A7"});
        field(2,tr("Accent color"),accents,accent_);
        glass_=new QCheckBox(tr("Use native glass"));
        glass_->setObjectName("appearanceGlass");
        form->addWidget(glass_,3,1);
        blur_=new QComboBox;
        blur_->setObjectName("appearanceBlur");
        blur_->addItems({tr("Clear · no blur"),tr("Standard · native blur"),tr("Strong · acrylic")});
        field(4,tr("Blur intensity"),blur_);
        auto *sliderRow=new QWidget;
        auto *slide=new QHBoxLayout(sliderRow);slide->setContentsMargins(0,0,0,0);
        transparency_=new QSlider(Qt::Horizontal);
        transparency_->setObjectName("appearanceTransparency");
        transparency_->setRange(0,MaxTransparency);
        transparency_->setMinimumHeight(24);
        percent_=new QLabel;
        percent_->setMinimumWidth(41);
        percent_->setAlignment(Qt::AlignVCenter|Qt::AlignRight);
        slide->addWidget(transparency_,1);slide->addWidget(percent_);
        field(5,tr("Transparency"),sliderRow,transparency_);
        description_=new QLabel;description_->setTextFormat(Qt::PlainText);description_->setWordWrap(true);
        description_->setProperty("muted",true);description_->setMinimumHeight(40);
        layout->addWidget(description_);
        auto *buttons=new QDialogButtonBox;
        auto *reset=buttons->addButton(tr("Reset to defaults"),QDialogButtonBox::ResetRole);
        reset->setObjectName("appearanceReset");
        reset->setAutoDefault(false);
        auto *cancel=buttons->addButton(QDialogButtonBox::Cancel);
        cancel->setObjectName("appearanceCancel");
        cancel->setAutoDefault(false);
        apply_=buttons->addButton(QDialogButtonBox::Apply);
        apply_->setAutoDefault(true);
        apply_->setDefault(true);
        apply_->setProperty("primaryAction",true);
        apply_->setObjectName("appearanceApply");
        layout->addWidget(buttons);
        connect(preset_,&QComboBox::currentIndexChanged,this,[this](int i){if (!syncing_) load(defaults(i));});
        connect(glass_,&QCheckBox::toggled,this,[this]{updatePreview();});
        connect(blur_,&QComboBox::currentIndexChanged,this,[this]{updatePreview();});
        connect(transparency_,&QSlider::valueChanged,this,[this]{updatePreview();});
        connect(reset,&QPushButton::clicked,this,[this]{load(Options{});});
        connect(cancel,&QPushButton::clicked,this,&QDialog::reject);
        connect(apply_,&QPushButton::clicked,this,[this]{
            if (save_(draft_)) accept();
            else description_->setText(tr("Appearance could not be saved. Check your settings permissions and try again."));
        });
        load(current());
        setMinimumWidth(434);
        adjustSize();
    }
};
} // namespace GraphiteAppearance
