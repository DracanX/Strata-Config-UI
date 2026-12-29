// bridge.cpp — fila de tarefas de domínio com uma única thread de trabalho.
#include "bridge.hpp"
#include "json_qt.hpp"
#include <memory>

Bridge::Bridge(QObject* parent) : QObject(parent) {
    worker_ = std::thread([this] { worker_loop(); });
}

Bridge::~Bridge() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
    }
    cv_.notify_one();
    if (worker_.joinable()) worker_.join();
}

qint64 Bridge::submit(std::function<sjson::Json()> fn) {
    qint64 id = next_id_.fetch_add(1);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        queue_.push_back(Task{id, std::move(fn)});
    }
    cv_.notify_one();
    return id;
}

qint64 Bridge::call(std::function<sjson::Json()> fn, std::function<void(const QJsonValue&)> cb) {
    // Cada tarefa conecta o próprio callback e o desconecta ao entregar o resultado.
    // O shared_ptr garante a liberação mesmo se a Bridge morrer antes do resultado.
    qint64 id = submit(std::move(fn));
    auto conn = std::make_shared<QMetaObject::Connection>();
    *conn = connect(this, &Bridge::finished, this,
                    [this, id, conn, cb = std::move(cb)](qint64 got, const QJsonValue& value) {
                        if (got == id) {
                            disconnect(*conn);
                            cb(value);
                        }
                    });
    return id;
}

void Bridge::worker_loop() {
    for (;;) {
        Task task;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [this] { return stop_ || !queue_.empty(); });
            if (stop_ && queue_.empty()) return;
            task = std::move(queue_.front());
            queue_.pop_front();
        }
        sjson::Json result;
        try {
            result = task.fn();
        } catch (const std::exception& ex) {
            result = sjson::Json::object();
            result.set("ok", sjson::Json::boolean(false));
            result.set("error", sjson::Json::string(std::string("erro interno: ") + ex.what()));
        } catch (...) {
            result = sjson::Json::object();
            result.set("ok", sjson::Json::boolean(false));
            result.set("error", sjson::Json::string("erro interno desconhecido"));
        }
        QJsonValue value = jq::from_json(result);
        QMetaObject::invokeMethod(
            this, [this, id = task.id, value]() { emit finished(id, value); }, Qt::QueuedConnection);
    }
}