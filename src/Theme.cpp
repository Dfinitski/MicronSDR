/*
 * This file is part of MicronSDR, a modified version of ExpertSDR (GPL v3 or later).
 *
 * Theme - see Theme.h.
 */
#include "Theme.h"

#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QWidget>
#include <QDebug>

namespace {

const char *const kThemeFile = ":/themes/deep_ocean.json";

QHash<QString, QString> &table()
{
    static QHash<QString, QString> t;
    static bool loaded = false;
    if(!loaded)
    {
        loaded = true;
        QFile f(kThemeFile);
        if(f.open(QIODevice::ReadOnly))
        {
            const QJsonObject colors = QJsonDocument::fromJson(f.readAll()).object().value("colors").toObject();
            for(auto it = colors.begin(); it != colors.end(); ++it)
                t.insert(it.key(), it.value().toString());
        }
        if(t.isEmpty())
            qWarning() << "Theme: no colours in" << kThemeFile;
    }
    return t;
}

// a value naming another token ({color.gray.900}) followed to its literal value
QString lookup(const QString &token, int depth = 0)
{
    const QString v = table().value(token);
    if(v.isEmpty())
    {
        qWarning() << "Theme: unknown colour" << token;
        return QStringLiteral("#ff00ff");          // well visible
    }
    if(v.startsWith('{') && v.endsWith('}') && depth < 8)
        return lookup(v.mid(1, v.size() - 2), depth + 1);
    return v;
}

} // namespace

QString Theme::color(const QString &token)
{
    return lookup(token);
}

QColor Theme::qcolor(const QString &token)
{
    const QString v = lookup(token);
    static const QRegularExpression rgba("^rgba?\\(\\s*(\\d+)\\s*,\\s*(\\d+)\\s*,\\s*(\\d+)\\s*(?:,\\s*([\\d.]+)\\s*)?\\)$");
    const QRegularExpressionMatch m = rgba.match(v);
    if(m.hasMatch())
        return QColor(m.captured(1).toInt(), m.captured(2).toInt(), m.captured(3).toInt(),
                      m.captured(4).isEmpty() ? 255 : int(m.captured(4).toDouble()));
    return QColor(v);
}

QString Theme::resolve(const QString &css)
{
    if(!css.contains(QLatin1String("{{")))
        return css;
    static const QRegularExpression re("\\{\\{\\s*([A-Za-z0-9_.\\-]+)\\s*\\}\\}");
    QString out;
    out.reserve(css.size());
    int pos = 0;
    QRegularExpressionMatchIterator it = re.globalMatch(css);
    while(it.hasNext())
    {
        const QRegularExpressionMatch m = it.next();
        out += css.mid(pos, m.capturedStart() - pos);
        out += lookup(m.captured(1));
        pos = m.capturedEnd();
    }
    out += css.mid(pos);
    return out;
}

QString Theme::styleSheet(const QString &path)
{
    QFile f(path);
    if(!f.open(QIODevice::ReadOnly | QIODevice::Text))
    {
        qWarning() << "Theme: no style sheet" << path;
        return QString();
    }
    return resolve(QString::fromUtf8(f.readAll()));
}

void Theme::applyToWidgetTree(QWidget *root)
{
    if(!root)
        return;
    QList<QWidget *> all = root->findChildren<QWidget *>();
    all.prepend(root);
    for(QWidget *w : all)
    {
        const QString ss = w->styleSheet();
        if(ss.contains(QLatin1String("{{")))
            w->setStyleSheet(resolve(ss));
    }
}
