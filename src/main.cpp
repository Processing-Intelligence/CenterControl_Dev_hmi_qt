/*
 * Copyright (c) 2026 Wolif
 * All rights reserved.
 */
#include <QApplication>
#include <QFile>
#include <QFont>
#include <QFontDatabase>
#include <QStringList>
#include <QTimer>

#include "mainwindow.h"
#include "mvc/controller.h"
#include "mvc/models.h"

// WSL 环境通常没有 CJK 字体，中文会渲染成方块/乱码。
// 这里从 Windows 字体目录加载微软雅黑（应用级注册，无需系统安装），
// Windows 本机构建时该路径不存在、自动跳过，无副作用。
void ensureCjkFont(QApplication& app) {
    const char* kCandidates[] = {
        "/mnt/c/Windows/Fonts/msyh.ttc",
        "/mnt/c/Windows/Fonts/msyhbd.ttc",
        "/mnt/c/Windows/Fonts/simhei.ttf",
        "/mnt/c/Windows/Fonts/simsun.ttc",
    };
    for (const char* path : kCandidates) {
        const int id = QFontDatabase::addApplicationFont(path);
        if (id >= 0) {
            const QStringList fams = QFontDatabase::applicationFontFamilies(id);
            if (!fams.isEmpty()) {
                QFont f(fams.first());
                f.setPixelSize(13);
                app.setFont(f);
                return;
            }
        }
    }
}

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);

    ensureCjkFont(app);

    QFile qss(":/styles.qss");
    if (qss.open(QIODevice::ReadOnly | QIODevice::Text)) {
        app.setStyleSheet(QString::fromUtf8(qss.readAll()));
    }

    // ---- MVC 组装：Model → View，Controller 持 Model 引用 ----
    wolif::hmi::AppModel appModel;
    wolif::hmi::RecipeModel recipeModel;
    wolif::hmi::ToolRackModel rackModel;
    wolif::hmi::DeviceModel devModel;
    wolif::hmi::TrajectoryModel trajModel;
    wolif::hmi::LogModel logModel;

    wolif::hmi::Controller ctrl(&appModel, &recipeModel, &rackModel,
                                &devModel, &trajModel, &logModel);

    MainWindow w(&appModel, &recipeModel, &rackModel,
                 &devModel, &trajModel, &logModel, &ctrl);
    w.resize(1280, 860);
    w.show();

    // 启动仿真（心跳 / 日志广播源）
    ctrl.startSim();

    // ---- 录制模式：--record-demo [输出目录]（offscreen 平台跑，自动退出） ----
    if (argc > 1 && QString::fromLocal8Bit(argv[1]) == "--record-demo") {
        const QString outDir = argc > 2 ? QString::fromLocal8Bit(argv[2]) : "rec";
        w.enableRecordDemo(outDir);
        QTimer::singleShot(32000, &app, &QApplication::quit);
    }

    return app.exec();
}
