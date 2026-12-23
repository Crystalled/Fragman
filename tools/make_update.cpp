#include "core/UpdatePackage.h"

#include <QCoreApplication>

#include <cstdio>

int main(int argc, char* argv[])
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments();
    if (args.size() != 5) {
        std::fprintf(stderr, "usage: make_update <app dir> <version> <output.pack> <output.json>\n");
        return 2;
    }
    QString error;
    if (!clipstudio::update::createPackage(args[1], args[2], args[3], args[4], &error)) {
        std::fprintf(stderr, "make_update: %s\n", qPrintable(error));
        return 1;
    }
    return 0;
}
