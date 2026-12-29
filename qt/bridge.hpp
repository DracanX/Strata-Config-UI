// bridge.hpp — executa chamadas de domínio em segundo plano e entrega o resultado
// na thread da interface (mesmo padrão do fetch() da tela web, mas sem HTTP).
#pragma once

#include <QMetaObject>
#include <QJsonValue>
#include <QObject>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>

#include "../src/json.hpp"

// Uma thread de trabalho consome uma fila de tarefas. Cada tarefa devolve um
// sjson::Json; o resultado é convertido para QJsonValue e entregue via signal
// finished(id, value) na thread da UI (QueuedConnection).
class Bridge : public QObject {
    Q_OBJECT
public:
    explicit Bridge(QObject* parent = nullptr);
    ~Bridge();

    // Envia fn para a fila; devolve o id do par id→callback.
    qint64 submit(std::function<sjson::Json()> fn);

    // Conveniência: submete e conecta o resultado a um callback direto.
    qint64 call(std::function<sjson::Json()> fn, std::function<void(const QJsonValue&)> cb);

signals:
    void finished(qint64 id, QJsonValue value);

private:
    struct Task {
        qint64 id;
        std::function<sjson::Json()> fn;
    };

    void worker_loop();

    std::thread worker_;
    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<Task> queue_;
    bool stop_ = false;
    std::atomic<qint64> next_id_{1};
};