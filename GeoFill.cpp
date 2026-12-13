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
#include <QCoreApplication>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>
#include <chrono>
#include <future>
#include <fstream>
#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#elif defined(__linux__)
#include <unistd.h>
#endif

namespace {
struct Memory {
    quint64 resident=0;
    quint64 available=0;
};
Memory sampleMemory() {
    Memory m;
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS counters{};
    counters.cb=sizeof(counters);
    if(GetProcessMemoryInfo(GetCurrentProcess(),&counters,sizeof(counters)))
        m.resident=counters.WorkingSetSize;
    MEMORYSTATUSEX stats{};
    stats.dwLength=sizeof(stats);
    if(GlobalMemoryStatusEx(&stats)) m.available=stats.ullAvailPhys;
#elif defined(__linux__)
    std::ifstream proc("/proc/self/statm");
    quint64 pages=0, rss=0;
    const auto size=sysconf(_SC_PAGESIZE);
    if(size>0 && (proc>>pages>>rss)) m.resident=rss*static_cast<quint64>(size);
    std::ifstream info("/proc/meminfo");
    std::string label,unit;
    quint64 value=0;
    while(info>>label>>value>>unit) {
        if(label=="MemAvailable:") { m.available=value*1024; break; }
    }
#elif defined(__APPLE__)
    mach_task_basic_info_data_t info{};
    mach_msg_type_number_t count=MACH_TASK_BASIC_INFO_COUNT;
    if(task_info(mach_task_self(),MACH_TASK_BASIC_INFO,reinterpret_cast<task_info_t>(&info),&count)==KERN_SUCCESS)
        m.resident=info.resident_size;
#endif
    return m;
}
QString formatMemory(quint64 bytes) {
    return bytes ? QString("%1 MiB").arg(bytes/1048576ULL) : QStringLiteral("n/a");
}

class FilterProgress final : public QDialog {
    geofill::Progress& state;
    QElapsedTimer clock;
    qint64 last=-1000;
    QLabel* stats;
    QProgressBar* bar;
    QPushButton* stop;
public:
    quint64 peak=0;
    FilterProgress(QWidget* parent,geofill::Progress& progress)
        :QDialog(parent),state(progress) {
        setWindowTitle("GeoFill 0.3.0 | Denoise 3D");
        setWindowModality(Qt::ApplicationModal);
        auto* layout=new QVBoxLayout(this);
        stats=new QLabel(this);
        stats->setMinimumWidth(440);
        bar=new QProgressBar(this);
        bar->setRange(0,1000);
        stop=new QPushButton("Cancel",this);
        layout->addWidget(stats); layout->addWidget(bar); layout->addWidget(stop);
        connect(stop,&QPushButton::clicked,this,[this]{ reject(); });
        clock.start();
    }
    void reject() override {
        state.cancel.store(true);
        stop->setEnabled(false);
        stop->setText("Cancelling...");
    }
    qint64 elapsed() const { return clock.elapsed(); }
    void updateStatus(const QString& phase,double fraction,std::size_t done,
                      std::size_t total,bool force=false) {
        const auto now=elapsed();
        if(!force && now-last<100) return;
        last=now;
        const auto mem=sampleMemory();
        peak=std::max(peak,mem.resident);
        bar->setValue(static_cast<int>(1000.0*fraction));
        stats->setText(QString("%1   %2 / %3 points\nBlocks: %4 / %5     CPU threads: %6     Time: %7 s\n"
                               "CloudCompare RAM: %8     Peak: %9\nAvailable system RAM: %10")
            .arg(phase).arg(qulonglong(done)).arg(qulonglong(total))
            .arg(qulonglong(state.finished.load())).arg(qulonglong(state.blocks.load()))
            .arg(state.workers.load()).arg(now/1000.0,0,'f',1)
            .arg(formatMemory(mem.resident)).arg(formatMemory(peak)).arg(formatMemory(mem.available)));
        QCoreApplication::processEvents();
    }
};
}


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
    dlg.setWindowTitle("GeoFill 0.3.0 | Denoise 3D");
    QFormLayout form(&dlg);
    QDoubleSpinBox radius,limit,gain,flatness;
    QSpinBox neighbors,cpu;
    cpu.setRange(0,static_cast<int>(geofill::availableThreads()));
    cpu.setSpecialValueText(QString("Auto (%1)").arg(geofill::availableThreads()));
    cpu.setValue(0);
    QCheckBox adaptive("Retry on a smaller radius near edges");
    adaptive.setChecked(true);
    radius.setDecimals(4); radius.setRange(0.0001,10000); radius.setValue(0.06); radius.setSingleStep(0.01);
    limit.setDecimals(4); limit.setRange(0.0001,10000); limit.setValue(0.01); limit.setSingleStep(0.001);
    gain.setRange(0.01,1); gain.setValue(0.75); gain.setSingleStep(0.05);
    flatness.setDecimals(3); flatness.setRange(0.001,0.5); flatness.setValue(0.08); flatness.setSingleStep(0.01);
    neighbors.setRange(3,256); neighbors.setValue(12);
    form.addRow(new QLabel("Overlapping 3D blocks. New XYZ cloud, original kept."));
    form.addRow("3D radius (cloud units)",&radius);
    form.addRow("Max movement (cloud units)",&limit);
    form.addRow("Strength",&gain);
    form.addRow("Max eigenvalue ratio",&flatness);
    form.addRow("Min neighbours",&neighbors);
    form.addRow("CPU threads",&cpu);
    form.addRow(&adaptive);
    QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    form.addRow(&buttons);
    connect(&buttons,&QDialogButtonBox::accepted,&dlg,&QDialog::accept);
    connect(&buttons,&QDialogButtonBox::rejected,&dlg,&QDialog::reject);
    if (dlg.exec()!=QDialog::Accepted) return;
    auto* cloud=selected(m_app->getSelectedEntities());
    if(!cloud) return;
    try {
        const auto n=cloud->size();
        if(!n) throw std::invalid_argument("Empty cloud.");
        const double scale=cloud->getGlobalScale();
        const geofill::Filter cfg{radius.value()*scale,limit.value()*scale,gain.value(),
                                  flatness.value(),neighbors.value(),adaptive.isChecked()};
        if(cfg.maxMove>cfg.radius) throw std::invalid_argument("Max movement must not exceed the 3D radius.");
        geofill::Progress pg;
        FilterProgress progress(m_app->getMainWindow(),pg);
        progress.show();
        progress.updateStatus("Preparing",0,0,n,true);
        const auto cancelled=[&](){
            if(!pg.cancel.load()) return false;
            progress.hide();
            m_app->dispToConsole(QString("[GeoFill] Cancelled after %1 s. No output added.")
                                 .arg(progress.elapsed()/1000.0,0,'f',2));
            return true;
        };
        if(cancelled()) return;
        const ccPointCloud* const input=cloud;
        const auto read=[input](unsigned i){
            const auto* p=input->getPoint(i);
            return geofill::Point{p->x,p->y,p->z};
        };
        // One compact, indexed buffer. The original XYZ stays in CloudCompare.
        std::unique_ptr<CCVector3[]> xyz;
        const unsigned threadLimit=static_cast<unsigned>(cpu.value());
        auto task=std::async(std::launch::async,[&]() {
            xyz.reset(new CCVector3[n]);
            geofill::filterBlocks(n,read,[&](unsigned i,geofill::Point p) {
                CCVector3 q(static_cast<PointCoordinateType>(p.x),static_cast<PointCoordinateType>(p.y),
                            static_cast<PointCoordinateType>(p.z));
                const auto delta=geofill::Point{q.x,q.y,q.z}-read(i);
                xyz[i]=geofill::dot(delta,delta)<=cfg.maxMove*cfg.maxMove ? q : *input->getPoint(i);
            },cfg,pg,threadLimit);
        });
        // Only this GUI thread handles widgets and the database. The modal
        // dialog stays up until the worker has joined, also after Esc or X.
        while(task.wait_for(std::chrono::milliseconds(45))!=std::future_status::ready) {
            const auto indexed=pg.indexed.load(), done=pg.processed.load();
            if(indexed<n) progress.updateStatus("Spatial index",0.15*indexed/n,indexed,n);
            else progress.updateStatus("Denoising",0.15+0.70*done/n,done,n);
        }
        task.get();
        if(cancelled()) return;
        progress.updateStatus("Building output",0.85,0,n,true);
        if(cancelled()) return;
        auto out=std::make_unique<ccPointCloud>(QString("%1 | GeoFill %2 | FILTERED XYZ")
            .arg(cloud->getName()).arg(cfg.adaptive?"Adaptive":"Fast"));
        out->copyGlobalShiftAndScale(*cloud);
        if(!out->reserve(n)) throw std::bad_alloc();
        for(unsigned i=0;i<n;++i) {
            if(i%32768==0) {
                progress.updateStatus("Building output",0.85+0.06*i/n,i,n);
                if(cancelled()) return;
            }
            out->addPoint(xyz[i]);
        }
        xyz.reset();
        const int sfIndex=out->addScalarField("GeoFill movement");
        if(sfIndex<0) throw std::bad_alloc();
        auto sf=out->getCCScalarField(sfIndex);
        if(!sf) throw std::bad_alloc();
        unsigned moved=0;
        for(unsigned i=0;i<n;++i) {
            if(i%32768==0) {
                progress.updateStatus("Measuring movement",0.91+0.08*i/n,i,n);
                if(cancelled()) return;
            }
            const auto* p=out->getPoint(i);
            const auto d=geofill::Point{p->x,p->y,p->z}-read(i);
            const double move=std::sqrt(geofill::dot(d,d))/scale;
            sf->setValue(i,static_cast<ScalarType>(move));
            if(move>0) ++moved;
        }
        progress.updateStatus("Finalizing",0.99,n,n,true);
        if(cancelled()) return;
        sf->computeMinAndMax();
        out->setCurrentDisplayedScalarField(sfIndex);
        out->showSF(true);
        out->setDisplay(cloud->getDisplay());
        progress.updateStatus("Ready",1,n,n,true);
        if(cancelled()) return;
        progress.hide();
        m_app->addToDB(out.release());
        m_app->dispToConsole(QString("[GeoFill 0.3.0] Moved %1 / %2. Blocks %3. Threads %4. "
            "Elapsed %5 s. Sampled peak CloudCompare RAM %6. Dense skipped %7.")
            .arg(moved).arg(n).arg(qulonglong(pg.finished.load())).arg(pg.workers.load())
            .arg(progress.elapsed()/1000.0,0,'f',2).arg(formatMemory(progress.peak))
            .arg(qulonglong(pg.dense.load())));
        m_app->dispToConsole(QString("[GeoFill] Radius %1, limit %2, strength %3, ratio %4, min neighbours %5.")
            .arg(radius.value()).arg(limit.value()).arg(gain.value()).arg(flatness.value()).arg(neighbors.value()));
    } catch (const std::bad_alloc&) {
        m_app->dispToConsole("[GeoFill] Not enough memory. Close unused clouds or crop the input. No partial result added.",
            ccMainAppInterface::ERR_CONSOLE_MESSAGE);
    } catch (const std::exception& e) {
        m_app->dispToConsole(QString("[GeoFill] %1").arg(QString::fromUtf8(e.what())),ccMainAppInterface::ERR_CONSOLE_MESSAGE);
    }
}
