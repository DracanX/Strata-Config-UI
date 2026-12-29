// json_qt.hpp — conversão entre o sjson::Json do domínio e os tipos do Qt.
// Inteiros continuam inteiros (round-trip íntegro); doubles mantêm o valor.
#pragma once


#include <QJsonArray>
#include <QJsonObject>
#include <QLocale>
#include <algorithm>
#include <QJsonValue>
#include <QString>

#include <cmath>
#include <vector>

#include "../src/json.hpp"

namespace jq {

inline QJsonValue from_json(const sjson::Json& j);

inline sjson::Json to_json(const QJsonValue& v);

inline QJsonArray from_array(const std::vector<sjson::Json>& items) {
    QJsonArray out;
    for (const auto& item : items) out.append(from_json(item));
    return out;
}

inline QJsonValue from_json(const sjson::Json& j) {
    switch (j.type) {
        case sjson::Json::Type::Null: return QJsonValue(QJsonValue::Null);
        case sjson::Json::Type::Bool: return j.b;
        case sjson::Json::Type::Int: return static_cast<double>(j.i);
        case sjson::Json::Type::Double: return j.d;
        case sjson::Json::Type::String: return QString::fromStdString(j.s);
        case sjson::Json::Type::Array: return from_array(j.a);
        case sjson::Json::Type::Object: {
            QJsonObject out;
            for (const auto& kv : j.o) out.insert(QString::fromStdString(kv.first), from_json(kv.second));
            return QJsonValue(out);
        }
    }
    return QJsonValue(QJsonValue::Null);
}

inline sjson::Json to_json(const QJsonValue& v) {
    switch (v.type()) {
        case QJsonValue::Undefined: return sjson::Json();
        case QJsonValue::Null: return sjson::Json();
        case QJsonValue::Bool: return sjson::Json::boolean(v.toBool());
        case QJsonValue::Double: {
            double d = v.toDouble();
            // o parser do sjson trata número sem casa decimal como Int; mantemos isso
            if (std::isfinite(d) && d == std::floor(d) && std::fabs(d) < 9.0e15)
                return sjson::Json::integer(static_cast<long long>(d));
            return sjson::Json::real(d);
        }
        case QJsonValue::String: return sjson::Json::string(v.toString().toStdString());
        case QJsonValue::Array: {
            sjson::Json out = sjson::Json::array();
            const QJsonArray arr = v.toArray();
            for (const QJsonValue& item : arr) out.a.push_back(to_json(item));
            return out;
        }
        case QJsonValue::Object: {
            sjson::Json out = sjson::Json::object();
            const QJsonObject obj = v.toObject();
            for (auto it = obj.constBegin(); it != obj.constEnd(); ++it)
                out.set(it.key().toStdString(), to_json(it.value()));
            return out;
        }
    }
    return sjson::Json();
}

// --- conveniências para ler o estado na tela ---------------------------------
inline QString qstr(const sjson::Json& j, const char* key) {
    const sjson::Json* v = j.find(key);
    if (!v || v->is_null()) return QString();
    return QString::fromStdString(v->to_display());
}

inline QString qstr_or(const sjson::Json& j, const char* key, const QString& fallback) {
    QString s = qstr(j, key);
    return s.isEmpty() ? fallback : s;
}

inline bool qbool(const sjson::Json& j, const char* key) {
    const sjson::Json* v = j.find(key);
    return v && v->as_bool();
}

// bytes -> "1.2 GB" / "512 MB" / "—" (a mesma formatação do console)
inline QString gb(double bytes) {
    if (bytes <= 0) return QStringLiteral("—");
    if (bytes < 1073741824.0) {
        long long mb = std::llround(bytes / 1048576.0);
        if (mb < 1) mb = 1;
        return QString::asprintf("%lld MB", mb);
    }
    return QString::asprintf("%.1f GB", bytes / 1073741824.0);
}

}  // namespace jq