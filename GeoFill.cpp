// SPDX-License-Identifier: GPL-3.0-or-later
#include "GeoFill.h"
#include "Denoise.h"
#include <QCheckBox>
#include <QElapsedTimer>
#include <ccMainAppInterface.h>
#include <ccPointCloud.h>
#include <QAction>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QMainWindow>
#include <QSpinBox>
#include <memory>

namespace {
ccPointCloud* selected(const ccHObject::Container& items) {
    if (items.size()!=1 || !items.front()->isA(CC_TYPES::POINT_CLOUD)) return nullptr;
    return static_cast<ccPointCloud*>(items.front());
}
}
GeoFill::GeoFill() : ccStdPluginInterface(":/CC/plugin/GeoFill/info.json") {}
QList<QAction*> GeoFill::getActions() {
    if (!action) {
        clean = new QAction(getIcon(),"Denoise 3D",this);
        clean->setToolTip("Reduce noise on local surfaces while guarding edges");
        connect(clean,&QAction::triggered,this,&GeoFill::filterCloud);
        clean->setEnabled(m_app && selected(m_app->getSelectedEntities()));
        action = new QAction(getIcon(),"Fill DTM gaps (IDW)",this);
        action->setToolTip(getDescription());
        action->setEnabled(m_app && selected(m_app->getSelectedEntities()));
        connect(action,&QAction::triggered,this,&GeoFill::run);
    }
    return {clean,action};
}
void GeoFill::onNewSelection(const ccHObject::Container& items) {
    if (clean) clean->setEnabled(selected(items)!=nullptr);
    if (action) action->setEnabled(selected(items)!=nullptr);
}
void GeoFill::run() {
    if (!m_app || !selected(m_app->getSelectedEntities())) return;
    QDialog dlg(m_app->getMainWindow());
    dlg.setWindowTitle("GeoFill | IDW");
    QFormLayout form(&dlg);
    QDoubleSpinBox step, range;
    QSpinBox radius, area;
    step.setDecimals(4); step.setRange(0.0001,10000); step.setValue(0.10); step.setSingleStep(0.01);
    range.setDecimals(3); range.setRange(0.001,10000); range.setValue(0.50); range.setSingleStep(0.05);
    radius.setRange(1,8); radius.setValue(3);
    area.setRange(1,100); area.setValue(9);
    form.addRow(new QLabel("Use ground points only. Output contains estimates only."));
    form.addRow("Grid step (cloud units)",&step);
    form.addRow("Search radius (cells)",&radius);
    form.addRow("Max hole area (cells)",&area);
    form.addRow("Max local Z range (cloud units)",&range);
    QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    form.addRow(&buttons);
    connect(&buttons,&QDialogButtonBox::accepted,&dlg,&QDialog::accept);
    connect(&buttons,&QDialogButtonBox::rejected,&dlg,&QDialog::reject);
    if (dlg.exec()!=QDialog::Accepted) return;
    auto* cloud = selected(m_app->getSelectedEntities());
    if (!cloud) return;
    try {
        const double scale = cloud->getGlobalScale();
        const geofill::Settings params{step.value()*scale, radius.value(), area.value(), range.value()*scale};
        auto points = geofill::interpolate(cloud->size(),[cloud](std::size_t i) {
            const auto* p = cloud->getPoint(static_cast<unsigned>(i));
            return geofill::Point{p->x,p->y,p->z};
        },params);
        if (points.empty()) {
            m_app->dispToConsole("[GeoFill] No eligible gaps for these settings.");
            return;
        }
        auto out = std::make_unique<ccPointCloud>(QString("%1 | GeoFill IDW | ESTIMATED").arg(cloud->getName()));
        out->copyGlobalShiftAndScale(*cloud);
        if (!out->reserve(static_cast<unsigned>(points.size()))) throw std::bad_alloc();
        for (const auto& p : points)
            out->addPoint(CCVector3(static_cast<PointCoordinateType>(p.x),
                                    static_cast<PointCoordinateType>(p.y),
                                    static_cast<PointCoordinateType>(p.z)));
        if (out->setColor(255,157,48)) out->showColors(true);
        out->setDisplay(cloud->getDisplay());
        m_app->addToDB(out.release());
        m_app->dispToConsole(QString("[GeoFill] %1 estimated points. Step %2, radius %3, area %4, Z range %5.")
            .arg(static_cast<unsigned>(points.size())).arg(step.value()).arg(radius.value()).arg(area.value()).arg(range.value()));
    } catch (const std::exception& e) {
        m_app->dispToConsole(QString("[GeoFill] %1").arg(QString::fromUtf8(e.what())),ccMainAppInterface::ERR_CONSOLE_MESSAGE);
    }
}

void GeoFill::filterCloud() {
    if (!m_app || !selected(m_app->getSelectedEntities())) return;
    QDialog dlg(m_app->getMainWindow());
    dlg.setWindowTitle("GeoFill | Denoise 3D");
    QFormLayout form(&dlg);
    QDoubleSpinBox radius,limit,gain,flatness;
    QSpinBox neighbors;
    QCheckBox adaptive("Retry on a smaller radius near edges");
    adaptive.setChecked(true);
    radius.setDecimals(4); radius.setRange(0.0001,10000); radius.setValue(0.06); radius.setSingleStep(0.01);
    limit.setDecimals(4); limit.setRange(0.0001,10000); limit.setValue(0.01); limit.setSingleStep(0.001);
    gain.setRange(0.01,1); gain.setValue(0.75); gain.setSingleStep(0.05);
    flatness.setDecimals(3); flatness.setRange(0.001,0.5); flatness.setValue(0.08); flatness.setSingleStep(0.01);
    neighbors.setRange(3,256); neighbors.setValue(12);
    form.addRow(new QLabel("New XYZ cloud, original kept. Start on a small crop."));
    form.addRow("3D radius (cloud units)",&radius);
    form.addRow("Max movement (cloud units)",&limit);
    form.addRow("Strength",&gain);
    form.addRow("Max eigenvalue ratio",&flatness);
    form.addRow("Min neighbours",&neighbors);
    form.addRow(&adaptive);
    QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    form.addRow(&buttons);
    connect(&buttons,&QDialogButtonBox::accepted,&dlg,&QDialog::accept);
    connect(&buttons,&QDialogButtonBox::rejected,&dlg,&QDialog::reject);
    if (dlg.exec()!=QDialog::Accepted) return;
    auto* cloud=selected(m_app->getSelectedEntities());
    if(!cloud) return;
    try {
        if(cloud->size()>2000000) throw std::length_error("Crop to at most 2 million points.");
        const double scale=cloud->getGlobalScale();
        const geofill::Filter cfg{radius.value()*scale,limit.value()*scale,gain.value(),
                                  flatness.value(),neighbors.value(),adaptive.isChecked()};
        std::vector<geofill::Point> src;
        src.reserve(cloud->size());
        for(unsigned i=0;i<cloud->size();++i) {
            const auto* p=cloud->getPoint(i);
            src.push_back({p->x,p->y,p->z});
        }
        QElapsedTimer timer;
        timer.start();
        const auto pts=geofill::denoise(src,cfg);
        const auto ms=timer.elapsed();
        auto out=std::make_unique<ccPointCloud>(QString("%1 | GeoFill %2 | FILTERED XYZ")
            .arg(cloud->getName()).arg(cfg.adaptive?"Adaptive":"Fast"));
        out->copyGlobalShiftAndScale(*cloud);
        if (!out->reserve(cloud->size())) throw std::bad_alloc();
        for(unsigned i=0;i<cloud->size();++i) {
            const auto& p=pts[i];
            CCVector3 q(static_cast<PointCoordinateType>(p.x),static_cast<PointCoordinateType>(p.y),
                        static_cast<PointCoordinateType>(p.z));
            const geofill::Point delta=geofill::Point{q.x,q.y,q.z}-src[i];
            if(geofill::dot(delta,delta)>cfg.maxMove*cfg.maxMove) q=*cloud->getPoint(i);
            out->addPoint(q);
        }
        const int sfIndex=out->addScalarField("GeoFill movement");
        if(sfIndex<0) throw std::bad_alloc();
        auto sf=out->getCCScalarField(sfIndex);
        if(!sf) throw std::bad_alloc();
        unsigned moved=0;
        for(unsigned i=0;i<cloud->size();++i) {
            const auto* p=out->getPoint(i);
            const auto d=geofill::Point{p->x,p->y,p->z}-src[i];
            const double move=std::sqrt(geofill::dot(d,d))/scale;
            sf->setValue(i,static_cast<ScalarType>(move));
            if(move>0) ++moved;
        }
        sf->computeMinAndMax();
        out->setCurrentDisplayedScalarField(sfIndex);
        out->showSF(true);
        out->setDisplay(cloud->getDisplay());
        const auto count=cloud->size();
        m_app->addToDB(out.release());
        m_app->dispToConsole(QString("[GeoFill] Moved %1 / %2. Filter time %3 ms. Radius %4, limit %5, strength %6, ratio %7, min neighbours %8.")
            .arg(moved).arg(count).arg(ms).arg(radius.value()).arg(limit.value()).arg(gain.value()).arg(flatness.value()).arg(neighbors.value()));
    } catch (const std::exception& e) {
        m_app->dispToConsole(QString("[GeoFill] %1").arg(QString::fromUtf8(e.what())),ccMainAppInterface::ERR_CONSOLE_MESSAGE);
    }
}
