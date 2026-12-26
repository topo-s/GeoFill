// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <ccStdPluginInterface.h>
#include <QObject>

class GeoFill final : public QObject, public ccStdPluginInterface {
    Q_OBJECT
    Q_INTERFACES(ccPluginInterface ccStdPluginInterface)
    Q_PLUGIN_METADATA(IID "org.geofill.cloudcompare.GeoFill" FILE "info.json")
public:
    GeoFill();
    QList<QAction*> getActions() override;
    void onNewSelection(const ccHObject::Container& selection) override;
private:
    QAction* action = nullptr;
    QAction* clean = nullptr;
    QAction* wallClean = nullptr;
    QAction* walls = nullptr;
    QAction* compare = nullptr;
    void fitWalls();
    void compareClouds();
    void filterCloud(bool wallMode);
    void run();
};
