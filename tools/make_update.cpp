// Writes the files the updater looks for in a release. Run while the packages are built.
#include "core/UpdatePackage.h"

#include <QCoreApplication>

#include <cstdio>

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments();
    QString error;
    bool ok = false;
    if (args.size() == 5) {
        ok = fragman::update::createPackage(args[1], args[2], args[3], args[4], &error);
    } else if (args.size() == 4) {
        ok = fragman::update::createImageManifest(args[1], args[2], args[3], &error);
    } else {
        std::fprintf(stderr, "usage: make_update <app dir> <version> <output.pack> <output.json>\n"
                             "       make_update <AppImage> <version> <output.json>\n");
        return 2;
    }
    if (!ok) {
        std::fprintf(stderr, "make_update: %s\n", qPrintable(error));
        return 1;
    }
    return 0;
}
