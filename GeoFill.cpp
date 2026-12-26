// SPDX-License-Identifier: GPL-3.0-or-later
#include "GeoFill.h"
#include "Denoise.h"
#include "WallFilter.h"
#include <QCheckBox>
#include <QElapsedTimer>
#include <ccMainAppInterface.h>
#include <ccPointCloud.h>
#include <ccPolyline.h>
#include "Inspect.h"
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
        setWindowTitle("GeoFill 0.5.0 | Denoise 3D");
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
        walls=new QAction(getIcon(),"Walls, lines and corners",this);
        compare=new QAction(getIcon(),"Before / After",this);
        walls->setToolTip("Fit vertical walls on a building or horizontal slice. Preview lines, corners and RMS.");
        compare->setToolTip("Select two clouds to inspect them at the same scale.");
        connect(walls,&QAction::triggered,this,&GeoFill::fitWalls);
        connect(compare,&QAction::triggered,this,&GeoFill::compareClouds);
        clean = new QAction(getIcon(),"Denoise 3D",this);
        clean->setToolTip("Reduce noise on local surfaces while guarding edges");
        connect(clean,&QAction::triggered,this,[this]{filterCloud(false);});
        wallClean = new QAction(getIcon(),"Denoise walls",this);
        wallClean->setToolTip("Smooth near-vertical planes, protecting corners, openings and separate layers");
        connect(wallClean,&QAction::triggered,this,[this]{filterCloud(true);});
        clean->setEnabled(m_app && selected(m_app->getSelectedEntities()));
        action = new QAction(getIcon(),"Fill DTM gaps (IDW)",this);
        action->setToolTip(getDescription());
        action->setEnabled(m_app && selected(m_app->getSelectedEntities()));
        connect(action,&QAction::triggered,this,&GeoFill::run);
    }
    if(m_app) onNewSelection(m_app->getSelectedEntities());
    return {clean,wallClean,walls,compare,action};
}
void GeoFill::onNewSelection(const ccHObject::Container& items) {
    if(walls) walls->setEnabled(selected(items)!=nullptr);
    if(compare) compare->setEnabled(items.size()==2 && items[0]->isA(CC_TYPES::POINT_CLOUD) &&
                                   items[1]->isA(CC_TYPES::POINT_CLOUD));
    if (clean) clean->setEnabled(selected(items)!=nullptr);
    if (wallClean) wallClean->setEnabled(selected(items)!=nullptr);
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

void GeoFill::filterCloud(bool wallMode) {
    if (!m_app || !selected(m_app->getSelectedEntities())) return;
    QDialog dlg(m_app->getMainWindow());
    dlg.setWindowTitle(wallMode?"GeoFill 0.5.0 | Denoise walls":"GeoFill 0.5.0 | Denoise 3D");
    QFormLayout form(&dlg);
    QDoubleSpinBox radius,limit,gain,flatness;
    QSpinBox neighbors,cpu;
    cpu.setRange(0,static_cast<int>(geofill::availableThreads()));
    cpu.setSpecialValueText(QString("Auto (%1)").arg(geofill::availableThreads()));
    cpu.setValue(0);
    QCheckBox adaptive("Retry on a smaller radius near edges");
    adaptive.setChecked(true);
    QCheckBox guard("Edge preservation | compare normals at two radii");
    guard.setChecked(true);
    QCheckBox preview("Before / After and RMS report");
    preview.setChecked(true);
    radius.setDecimals(4); radius.setRange(0.0001,10000); radius.setValue(0.06); radius.setSingleStep(0.01);
    limit.setDecimals(4); limit.setRange(0.0001,10000); limit.setValue(0.01); limit.setSingleStep(0.001);
    gain.setRange(0.01,1); gain.setValue(0.75); gain.setSingleStep(0.05);
    flatness.setDecimals(3); flatness.setRange(0.001,0.5); flatness.setValue(0.08); flatness.setSingleStep(0.01);
    neighbors.setRange(3,256); neighbors.setValue(12);
    QDoubleSpinBox ux,uy,uz;
    if(wallMode) {
        form.addRow(new QLabel("New XYZ cloud. Edge protection is always active.\n"
            "Defaults assume metres and Z up. Adjust the up vector for tilted scans."));
        radius.setValue(.10);
        form.addRow("Cell size (cloud units)",&radius);
        auto* axes=new QHBoxLayout;
        for(auto* field:{&ux,&uy,&uz}) {
            field->setRange(-1,1);
            field->setDecimals(5);
            field->setSingleStep(.01);
            axes->addWidget(field);
        }
        uz.setValue(1);
        form.addRow("Up vector (X, Y, Z)",axes);
        limit.setToolTip("At most 15% of the cell size.");
    } else {
        form.addRow(new QLabel("Overlapping 3D blocks. New XYZ cloud, original kept."));
        form.addRow("3D radius (cloud units)",&radius);
    }
    form.addRow("Max movement (cloud units)",&limit);
    form.addRow("Strength",&gain);
    if(!wallMode) {
        form.addRow("Max eigenvalue ratio",&flatness);
        form.addRow("Min neighbours",&neighbors);
    }
    form.addRow("CPU threads",&cpu);
    if(!wallMode) {
        form.addRow(&adaptive);
        form.addRow(&guard);
    }
    form.addRow(&preview);
    QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    form.addRow(&buttons);
    connect(&buttons,&QDialogButtonBox::accepted,&dlg,[&]{
        if(wallMode && limit.value()>radius.value()*.15+1e-12)
            QMessageBox::warning(&dlg,"Denoise walls","Max movement must be at most 15% of the cell size.");
        else if(wallMode && !ux.value() && !uy.value() && !uz.value())
            QMessageBox::warning(&dlg,"Denoise walls","Set a non-zero up vector.");
        else dlg.accept();
    });
    connect(&buttons,&QDialogButtonBox::rejected,&dlg,&QDialog::reject);
    if (dlg.exec()!=QDialog::Accepted) return;
    auto* cloud=selected(m_app->getSelectedEntities());
    if(!cloud) return;
    try {
        const auto n=cloud->size();
        if(!n) throw std::invalid_argument("Empty cloud.");
        const double scale=cloud->getGlobalScale();
        const geofill::Filter cfg{radius.value()*scale,limit.value()*scale,gain.value(),
                                  flatness.value(),neighbors.value(),adaptive.isChecked(),guard.isChecked()};
        if(cfg.maxMove>cfg.radius) throw std::invalid_argument("Max movement must not exceed the 3D radius.");
        geofill::Progress pg;
        const geofill::WallSettings settings{{ux.value(),uy.value(),uz.value()},cfg.radius,cfg.maxMove,cfg.strength};
        FilterProgress progress(m_app->getMainWindow(),pg);
        progress.setWindowTitle(dlg.windowTitle());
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
            auto store=[&](unsigned i,geofill::Point p) {
                CCVector3 q(static_cast<PointCoordinateType>(p.x),static_cast<PointCoordinateType>(p.y),
                            static_cast<PointCoordinateType>(p.z));
                const auto src=read(i);
                auto delta=geofill::Point{q.x,q.y,q.z}-src;
                if(wallMode && geofill::dot(delta,delta)>cfg.maxMove*cfg.maxMove) {
                    // A correction at the cap can round outwards in float XYZ.
                    const auto err=geofill::Point{q.x,q.y,q.z}-p;
                    const double ratio=std::max(0.,1-2*std::sqrt(geofill::dot(err,err))/cfg.maxMove);
                    const auto reduced=src+(p-src)*ratio;
                    q=CCVector3(PointCoordinateType(reduced.x),PointCoordinateType(reduced.y),PointCoordinateType(reduced.z));
                    delta=geofill::Point{q.x,q.y,q.z}-src;
                }
                xyz[i]=geofill::dot(delta,delta)<=cfg.maxMove*cfg.maxMove ? q : *input->getPoint(i);
                return geofill::Point{xyz[i].x,xyz[i].y,xyz[i].z};
            };
            if(wallMode) geofill::filterWalls(n,read,store,settings,pg,threadLimit);
            else geofill::filterBlocks(n,read,store,cfg,pg,threadLimit);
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
            .arg(cloud->getName()).arg(wallMode?"Denoise walls":(cfg.adaptive?"Adaptive":"Fast")));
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
        double sumMoves=0,peakMove=0;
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
            sumMoves+=move*move; peakMove=std::max(peakMove,move);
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
        const double pre=pg.measured ? std::sqrt(pg.beforeSquared/pg.measured)/scale : 0;
        const double post=pg.measured ? std::sqrt(pg.afterSquared/pg.measured)/scale : 0;
        auto report=QString("[GeoFill] Local plane RMS (cloud units): %1 | support %2 / %3 | moved %4 | RMS movement %5 | max %6")
            .arg(pg.measured ? QString("%1 -> %2").arg(pre,0,'g',6).arg(post,0,'g',6) : QStringLiteral("n/a"))
            .arg(qulonglong(pg.measured)).arg(n).arg(moved)
            .arg(std::sqrt(sumMoves/n),0,'g',6).arg(peakMove,0,'g',6);
        if(!wallMode) report+=QString(" | edge guarded %1").arg(qulonglong(pg.guarded));
        std::ostringstream csv;
        csv.imbue(std::locale::classic());
        csv<<std::setprecision(12)<<"points,local_plane_support,rms_before,rms_after,moved,rms_move,max_move,"
           <<(wallMode?"cell_size,up_x,up_y,up_z":"guarded,dense_skipped,radius")<<",strength,limit,units\n"
           <<n<<','<<pg.measured<<',';
        if(pg.measured) csv<<pre<<','<<post;
        else csv<<',';
        csv<<','<<moved<<','<<std::sqrt(sumMoves/n)<<','<<peakMove<<',';
        if(wallMode) csv<<radius.value()<<','<<ux.value()<<','<<uy.value()<<','<<uz.value();
        else csv<<pg.guarded<<','<<pg.dense.load()<<','<<radius.value();
        csv<<','<<gain.value()<<','<<limit.value()<<",cloud_units\n";
        m_app->dispToConsole(report);
        auto* filtered=out.get();
        m_app->addToDB(out.release());
        m_app->dispToConsole(QString("[GeoFill 0.5.0] Moved %1 / %2. Blocks %3. Threads %4. "
            "Elapsed %5 s. Sampled peak CloudCompare RAM %6. Dense skipped %7.")
            .arg(moved).arg(n).arg(qulonglong(pg.finished.load())).arg(pg.workers.load())
            .arg(progress.elapsed()/1000.0,0,'f',2).arg(formatMemory(progress.peak))
            .arg(qulonglong(pg.dense.load())));
        if(wallMode) m_app->dispToConsole(QString("[GeoFill] Wall cell %1, limit %2, strength %3, up (%4, %5, %6).")
            .arg(radius.value()).arg(limit.value()).arg(gain.value()).arg(ux.value()).arg(uy.value()).arg(uz.value()));
        else m_app->dispToConsole(QString("[GeoFill] Radius %1, limit %2, strength %3, ratio %4, min neighbours %5.")
            .arg(radius.value()).arg(limit.value()).arg(gain.value()).arg(flatness.value()).arg(neighbors.value()));
        if(preview.isChecked()) geofill::ui::inspect(m_app->getMainWindow(),*cloud,*filtered,
            report+"\nResiduals to fixed local planes, not absolute accuracy. The output is already in DB Tree.",csv.str(),nullptr,true);
    } catch (const std::bad_alloc&) {
        m_app->dispToConsole("[GeoFill] Not enough memory. Close unused clouds or crop the input. No partial result added.",
            ccMainAppInterface::ERR_CONSOLE_MESSAGE);
    } catch (const std::exception& e) {
        m_app->dispToConsole(QString("[GeoFill] %1").arg(QString::fromUtf8(e.what())),ccMainAppInterface::ERR_CONSOLE_MESSAGE);
    }
}

void GeoFill::compareClouds() {
    if(!m_app)return;
    const auto& items=m_app->getSelectedEntities();
    if(items.size()!=2 || !items[0]->isA(CC_TYPES::POINT_CLOUD) ||
       !items[1]->isA(CC_TYPES::POINT_CLOUD))return;
    auto* a=static_cast<ccPointCloud*>(items[0]);
    auto* b=static_cast<ccPointCloud*>(items[1]);
    if(a->getName().contains(" | GeoFill") && !b->getName().contains(" | GeoFill"))std::swap(a,b);
    try {
        geofill::ui::inspect(m_app->getMainWindow(),*a,*b,
            "Shared global coordinates and scale. Compare registered clouds. No alignment is applied.");
    } catch(const std::exception& e) {
        m_app->dispToConsole(QString::fromUtf8(e.what()),ccMainAppInterface::ERR_CONSOLE_MESSAGE);
    }
}

namespace {
CCVector3 asVector(geofill::Point p) {
    return CCVector3(static_cast<PointCoordinateType>(p.x),static_cast<PointCoordinateType>(p.y),
                     static_cast<PointCoordinateType>(p.z));
}
template<class T>
void attach(ccHObject& parent,std::unique_ptr<T> child) {
    if(!parent.addChild(child.get()))throw std::bad_alloc();
    child.release();
}
void addFeatures(ccHObject& group,const ccPointCloud& input,const geofill::survey::Plan& plan) {
    unsigned id=0;
    for(const auto& wall:plan.walls) {
        auto vertices=std::make_unique<ccPointCloud>("Vertices");
        vertices->copyGlobalShiftAndScale(input);
        if(!vertices->reserve(2))throw std::bad_alloc();
        vertices->addPoint(asVector(wall.at(wall.start,plan.level)));
        vertices->addPoint(asVector(wall.at(wall.end,plan.level)));
        vertices->setEnabled(false);
        auto poly=std::make_unique<ccPolyline>(vertices.get());
        attach(*poly,std::move(vertices));
        if(!poly->reserve(2) || !poly->addPointIndex(0,2))throw std::bad_alloc();
        poly->setName(QString("Wall %1").arg(++id));
        poly->set2DMode(false);poly->setClosed(false);
        poly->setColor(ccColor::cyanRGB);poly->showColors(true);poly->setWidth(2);
        attach(group,std::move(poly));
    }
    if(!plan.corners.empty()) {
        auto corners=std::make_unique<ccPointCloud>("GeoFill | Estimated corners");
        corners->copyGlobalShiftAndScale(input);
        if(!corners->reserve(static_cast<unsigned>(plan.corners.size())))throw std::bad_alloc();
        for(const auto& c:plan.corners)corners->addPoint(asVector(c.p));
        if(corners->setColor(255,160,20))corners->showColors(true);
        corners->setPointSize(6);
        attach(group,std::move(corners));
    }
}
}
void GeoFill::fitWalls() {
    using namespace geofill;
    using namespace geofill::survey;
    if(!m_app || !selected(m_app->getSelectedEntities()))return;
    QDialog dlg(m_app->getMainWindow());
    dlg.setWindowTitle("GeoFill 0.5.0 | Walls, lines and corners");
    QFormLayout form(&dlg);
    form.addRow(new QLabel("Use a wall crop or horizontal slice. Z must be vertical.\n"
                           "Distances use cloud units. Default settings assume metres."));
    QDoubleSpinBox tolerance,length,gap,snap,gain,move;
    for(auto* field:{&tolerance,&length,&gap,&snap,&move}) {
        field->setDecimals(4);field->setRange(.0001,100000);field->setSingleStep(.005);
    }
    tolerance.setValue(.015); length.setValue(.5); gap.setValue(.20);
    snap.setMinimum(0);snap.setValue(.08);move.setMinimum(0);move.setValue(.010);
    gain.setRange(0,1);gain.setValue(.75);gain.setSingleStep(.05);
    QSpinBox support,maximum;
    support.setRange(5,40000);support.setValue(35);
    maximum.setRange(1,100);maximum.setValue(16);
    QCheckBox protect("Keep points shared by two planes unchanged");
    protect.setChecked(true);
    form.addRow("Plane tolerance",&tolerance);
    form.addRow("Min segment length",&length);
    form.addRow("Split at gaps larger than",&gap);
    form.addRow("Max corner extension (0 = off)",&snap);
    form.addRow("Min support in sample",&support);
    form.addRow("Max segments",&maximum);
    form.addRow("Projection strength (0 = lines only)",&gain);
    form.addRow("Max XY movement",&move);
    form.addRow(&protect);
    form.addRow(new QLabel("Preview first. DXF in global coordinates at the median sample Z."));
    QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    form.addRow(&buttons);
    connect(&buttons,&QDialogButtonBox::accepted,&dlg,&QDialog::accept);
    connect(&buttons,&QDialogButtonBox::rejected,&dlg,&QDialog::reject);
    if(dlg.exec()!=QDialog::Accepted)return;
    auto* cloud=selected(m_app->getSelectedEntities());
    if(!cloud)return;
    try {
        const auto n=cloud->size();
        const double scale=cloud->getGlobalScale();
        const Options opt{tolerance.value()*scale,length.value()*scale,gap.value()*scale,
                          snap.value()*scale,move.value()*scale,gain.value(),support.value(),
                          maximum.value(),protect.isChecked()};
        const auto read=[cloud](std::size_t i){
            const auto* p=cloud->getPoint(static_cast<unsigned>(i));
            return Point{p->x,p->y,p->z};
        };
        Progress state;
        FilterProgress progress(m_app->getMainWindow(),state);
        state.workers=1;
        progress.show();
        progress.updateStatus("Finding walls",0,0,n,true);
        const auto plan=detect(n,read,opt,[&](double f){
            progress.updateStatus(f<.12?"Sampling":"Fitting vertical planes",.50*f,
                                  static_cast<std::size_t>(std::min(f/.12,1.)*n),n);
            return !state.cancel.load();
        });
        if(state.cancel.load())return;
        if(plan.walls.empty()) {
            progress.hide();
            QMessageBox::information(m_app->getMainWindow(),"GeoFill",
                "No supported wall. Try a horizontal slice or review the tolerance, gap and minimum length.");
            return;
        }
        const bool adjust=opt.gain>0 && opt.move>0;
        std::unique_ptr<ccPointCloud> out;
        if(adjust) {
            out=std::make_unique<ccPointCloud>(QString("%1 | GeoFill Walls | FITTED XYZ").arg(cloud->getName()));
            out->copyGlobalShiftAndScale(*cloud);
            if(!out->reserve(n))throw std::bad_alloc();
        }
        std::vector<Quality> perWall(plan.walls.size());
        Quality total;
        unsigned moved=0,guarded=0;
        for(unsigned i=0;i<n;++i) {
            if(i%8192==0) {
                progress.updateStatus("Checking wall residuals",.5+.49*i/n,i,n);
                if(state.cancel.load())return;
            }
            const auto p=read(i);
            const auto pr=project(plan,opt,p);
            auto stored=asVector(pr.point);
            Point q{stored.x,stored.y,stored.z};
            double d=std::sqrt(dot(q-p,q-p));
            if(d>opt.move) {q=p;stored=asVector(p);d=0;}
            if(adjust)out->addPoint(stored);
            if(pr.id<0)continue;
            if(pr.protectedEdge)++guarded;
            if(d>0)++moved;
            const auto& w=plan.walls[pr.id];
            const double before=w.residual(p)/scale,after=w.residual(q)/scale;
            total.add(before,after,d/scale);perWall[pr.id].add(before,after,d/scale);
        }
        if(!total.count)throw std::runtime_error("No supported wall points.");
        const double level=plan.level/scale-cloud->getGlobalShift().z;
        progress.updateStatus("Ready",1,n,n,true);
        if(state.cancel.load())return;
        progress.hide();
        const auto summary=QString("%1 segments | %2 estimated corners | Z %3 | matched %4 of %5 | moved %6 | protected %7\n"
            "Fixed vertical planes: RMS %8 -> %9 cloud units. Internal fit only. Check the overlay before use.")
            .arg(qulonglong(plan.walls.size())).arg(qulonglong(plan.corners.size())).arg(level,0,'f',4)
            .arg(qulonglong(total.count)).arg(n).arg(moved).arg(guarded)
            .arg(total.rms(total.before),0,'g',6).arg(total.rms(total.after),0,'g',6);
        m_app->dispToConsole("[GeoFill] "+summary);
        std::ostringstream csv;
        csv.imbue(std::locale::classic());
        csv<<std::setprecision(15)<<"wall,support,rms_before,rms_after,rms_move,max_move,global_z,x1,y1,x2,y2,units\n";
        auto row=[&](const Quality& q){
            csv<<','<<q.count<<',';
            if(q.count) csv<<q.rms(q.before)<<','<<q.rms(q.after)<<','<<q.rms(q.movement)<<','<<q.peak;
            else csv<<",,,";
            csv<<','<<level;
        };
        csv<<"total";row(total);csv<<",,,,,cloud_units\n";
        for(std::size_t i=0;i<perWall.size();++i) {
            const auto& w=plan.walls[i];
            const auto a=geofill::ui::global(*cloud,w.at(w.start,plan.level));
            const auto b=geofill::ui::global(*cloud,w.at(w.end,plan.level));
            csv<<i+1;row(perWall[i]);csv<<','<<a.x<<','<<a.y<<','<<b.x<<','<<b.y<<",cloud_units\n";
        }
        if(!geofill::ui::inspect(m_app->getMainWindow(),*cloud,adjust?*out:*cloud,summary,csv.str(),&plan))return;
        auto group=std::make_unique<ccHObject>(QString("%1 | GeoFill 0.5.0 | Estimated walls").arg(cloud->getName()));
        if(out)attach(*group,std::move(out));
        addFeatures(*group,*cloud,plan);
        group->setDisplay_recursive(cloud->getDisplay());
        m_app->addToDB(group.release());
    } catch(const std::exception& e) {
        m_app->dispToConsole(QString("[GeoFill] %1").arg(QString::fromUtf8(e.what())),ccMainAppInterface::ERR_CONSOLE_MESSAGE);
    }
}
