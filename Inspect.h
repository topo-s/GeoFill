// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "Survey.h"
#include <ccPointCloud.h>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSaveFile>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QCheckBox>

namespace geofill::ui {
using namespace geofill::survey;
inline void save(QWidget* parent,const QString& name,const std::string& data) {
    auto path=QFileDialog::getSaveFileName(parent,"GeoFill export",name,
        name.endsWith(".csv")?"CSV (*.csv)":"Drawing (*.dxf)");
    if(path.isEmpty())return;
    if(!path.endsWith(name.right(4),Qt::CaseInsensitive))path+=name.right(4);
    QSaveFile file(path);
    if(!file.open(QIODevice::WriteOnly) ||
       file.write(data.data(),qint64(data.size()))!=qint64(data.size()) || !file.commit())
        QMessageBox::warning(parent,"GeoFill",file.errorString());
}
inline Point global(const ccPointCloud& cloud,Point p) {
    const auto& shift=cloud.getGlobalShift();
    return p*(1/cloud.getGlobalScale())-Point{shift.x,shift.y,shift.z};
}
inline std::string drawing(const ccPointCloud& cloud,const Plan& plan) {
    const auto& v=cloud.getGlobalShift();
    return dxf(plan,cloud.getGlobalScale(),{v.x,v.y,v.z});
}
// The two panes use the same camera, scale, sampling stride and point size.
class PairView final : public QWidget {
    std::vector<Point> samples[2];
    std::vector<std::pair<Point,Point>> lines;
    std::vector<Point> joints;
    QPointF last,pan,middle;
    double zoom=1,spanX=1,spanY=1;
    int view=0;
    bool overlay=true,highlight=false;
    QPointF xy(Point p) const {
        return {view==2?p.y:p.x,view==0?-p.y:-p.z};
    }
    double pixelsPerUnit() const {
        return .92*zoom*std::min((width()/2.0)/spanX,(height()-36.0)/spanY);
    }
    QPointF center(int pane) const {
        return {width()*(pane?.75:.25),(height()+30.)/2};
    }
public:
    PairView(const ccPointCloud& a,const ccPointCloud& b,const Plan* plan,QWidget* parent)
        :QWidget(parent) {
        setMinimumSize(550,250);
        for(int side=0;side<2;++side){
            const auto& cloud=side?b:a;
            const std::size_t n=cloud.size();
            const auto step=std::max<std::size_t>(1,(n+249999)/250000);
            for(std::size_t i=0;i<n;i+=step) {
                const auto* p=cloud.getPoint(static_cast<unsigned>(i));
                const auto q=global(cloud,{p->x,p->y,p->z});
                if(std::isfinite(q.x)&&std::isfinite(q.y)&&std::isfinite(q.z))
                    samples[side].push_back(q);
            }
            if(samples[side].empty())throw std::invalid_argument("No valid XYZ for preview.");
        }
        if(plan) {
            for(const auto& w:plan->walls)lines.emplace_back(global(a,w.at(w.start,plan->level)),global(a,w.at(w.end,plan->level)));
            for(const auto& c:plan->corners)joints.push_back(global(a,c.p));
        }
        reset(0);
    }
    void reset(int projection) {
        view=projection; zoom=1; pan={};
        auto lo=xy(samples[0][0]),hi=lo;
        for(const auto& list:samples)for(auto p:list){
            auto v=xy(p);
            lo.setX(std::min(lo.x(),v.x()));lo.setY(std::min(lo.y(),v.y()));
            hi.setX(std::max(hi.x(),v.x()));hi.setY(std::max(hi.y(),v.y()));
        }
        middle=(lo+hi)*.5;
        spanX=std::max(1e-8,hi.x()-lo.x());spanY=std::max(1e-8,hi.y()-lo.y());
        update();
    }
    void showLines(bool on){overlay=on;update();}
    void showMovement(bool on){highlight=on;update();}
protected:
    void wheelEvent(QWheelEvent* e) override {
        const double next=std::clamp(zoom*std::pow(1.2,e->angleDelta().y()/120.),.5,5000.);
        const QPointF focus=e->position()-center(e->position().x()>=width()/2.);
        pan=focus-(focus-pan)*(next/zoom);
        zoom=next;update();e->accept();
    }
    void mousePressEvent(QMouseEvent* e) override {last=e->position();}
    void mouseMoveEvent(QMouseEvent* e) override {
        if(e->buttons()&Qt::LeftButton){pan+=e->position()-last;last=e->position();update();}
    }
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.fillRect(rect(),QColor("#f5f8fa"));
        const double factor=pixelsPerUnit();
        for(int side=0;side<2;++side) {
            const int w=width()/2;
            painter.save();
            painter.setClipRect(side*w,30,w-1,height()-30);
            const auto screen=[&](Point p){return (xy(p)-middle)*factor+center(side)+pan;};
            painter.setPen(QPen(QColor("#163449"),1));
            std::vector<QPointF> visible,moved;
            visible.reserve(samples[side].size());
            for(std::size_t i=0;i<samples[side].size();++i){
                auto p=samples[side][i];
                auto pt=screen(p);
                if(pt.x()<side*w || pt.x()>=(side+1)*w || pt.y()<30 || pt.y()>=height()) continue;
                if(side && highlight && samples[0].size()==samples[1].size()){
                    auto d=p-samples[0][i];
                    if(dot(d,d)>0){moved.push_back(pt);continue;}
                }
                visible.push_back(pt);
            }
            if(!visible.empty())painter.drawPoints(visible.data(),static_cast<int>(visible.size()));
            if(!moved.empty()){
                painter.setPen(QPen(QColor("#d64f0a"),2));
                painter.drawPoints(moved.data(),static_cast<int>(moved.size()));
            }
            if(side && overlay && view==0) {
                painter.setPen(QPen(QColor("#00836b"),2));
                for(auto& line:lines)painter.drawLine(screen(line.first),screen(line.second));
                painter.setPen(QPen(QColor("#d64f0a"),2));
                for(auto c:joints)painter.drawEllipse(screen(c),4.,4.);
            }
            painter.restore();
            painter.fillRect(side*w,0,w,30,QColor("#15354b"));
            painter.setPen(Qt::white);
            painter.drawText(side*w+10,20,QString("%1   |   %2 pts   |   %3 units / 100 px")
                .arg(side?"After":"Before").arg(qulonglong(samples[side].size())).arg(100/factor,0,'g',4));
        }
        painter.setPen(QColor("#8899a5"));painter.drawLine(width()/2,0,width()/2,height());
    }
};
inline bool inspect(QWidget* parent,const ccPointCloud& a,const ccPointCloud& b,
                    const QString& summary,const std::string& csv={},const Plan* plan=nullptr,
                    bool pairedFilter=false) {
    QDialog dlg(parent);
    dlg.setWindowTitle("GeoFill 0.5.0 | Before / After");
    dlg.resize(1080,680);
    auto* layout=new QVBoxLayout(&dlg);
    auto* header=new QLabel(QString("Before: %1\nAfter: %2\n%3").arg(a.getName(),b.getName(),summary));
    header->setTextFormat(Qt::PlainText); header->setWordWrap(true);
    layout->addWidget(header);
    auto* controls=new QHBoxLayout();
    auto* orientation=new QComboBox;
    orientation->addItems({"XY | Top","XZ | Front","YZ | Side"});
    controls->addWidget(orientation);
    auto* reset=new QPushButton("Reset");
    controls->addWidget(reset);
    auto* overlay=new QCheckBox("Lines and corners (XY)");
    overlay->setChecked(true);overlay->setVisible(plan!=nullptr);
    controls->addWidget(overlay);
    auto* highlight=new QCheckBox("Moved points in orange (3D)");
    highlight->setVisible(pairedFilter);
    highlight->setChecked(pairedFilter);
    controls->addWidget(highlight);
    controls->addStretch();
    controls->addWidget(new QLabel("Wheel: zoom   |   Drag: pan   |   Preview up to 250k points per pane"));
    layout->addLayout(controls);
    auto* view=new PairView(a,b,plan,&dlg);
    view->showMovement(pairedFilter);
    QObject::connect(highlight,&QCheckBox::toggled,view,&PairView::showMovement);
    layout->addWidget(view,1);
    QObject::connect(orientation,&QComboBox::currentIndexChanged,view,&PairView::reset);
    QObject::connect(reset,&QPushButton::clicked,&dlg,[=]{view->reset(orientation->currentIndex());});
    QObject::connect(overlay,&QCheckBox::toggled,view,&PairView::showLines);
    auto* buttons=new QDialogButtonBox;
    if(!csv.empty()){
        auto* report=buttons->addButton("Save RMS CSV",QDialogButtonBox::ActionRole);
        QObject::connect(report,&QPushButton::clicked,&dlg,[&]{save(&dlg,"GeoFill-RMS.csv",csv);});
    }
    if(plan) {
        auto* cad=buttons->addButton("Save DXF",QDialogButtonBox::ActionRole);
        QObject::connect(cad,&QPushButton::clicked,&dlg,[&]{save(&dlg,"GeoFill-walls.dxf",drawing(a,*plan));});
        buttons->addButton("Add to DB Tree",QDialogButtonBox::AcceptRole);
        buttons->addButton(QDialogButtonBox::Cancel);
    } else buttons->addButton(QDialogButtonBox::Close);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dlg,&QDialog::accept);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&dlg,&QDialog::reject);
    layout->addWidget(buttons);
    return dlg.exec()==QDialog::Accepted;
}
} // namespace geofill::ui
