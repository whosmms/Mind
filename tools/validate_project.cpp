#include "services/FileService.h"
#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <cstdio>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() != 2)
        return 2;
    const auto project = lingya::FileService::load(args.at(1));
    const auto *value = std::get_if<lingya::Project>(&project);
    if (!value)
        return 1;
    const auto output =
        QJsonDocument(QJsonObject{{"title", value->title}}).toJson(QJsonDocument::Compact);
    return std::fwrite(output.constData(), 1, output.size(), stdout) ==
                   static_cast<size_t>(output.size())
               ? 0
               : 2;
}
