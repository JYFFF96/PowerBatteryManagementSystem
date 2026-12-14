#pragma once
#include <QFile>
#include <QMutex>
#include <QThread>
#include <QWaitCondition>

// The file belongs exclusively to the worker. Stop drains all accepted rows.
class CsvWriter final : public QThread {
public:
    ~CsvWriter() override { finish(); }
    void begin(const QString &path, const QByteArray &header) {
        finish();
        path_=path;
        pending_=header;
        error_.clear();
        bytes_=0;
        stopping_=false;
        start();
    }
    void append(const QByteArray &row) {
        QMutexLocker lock(&mutex_);
        if (stopping_ || !error_.isEmpty()) return;
        if (pending_.size()+row.size()>8*1024*1024) {
            error_=QStringLiteral("磁盘写入过慢，录制已中断");
            stopping_=true;
        } else pending_+=row;
        if (stopping_ || pending_.size()>=65536) ready_.wakeOne();
    }
    void finish() {
        { QMutexLocker lock(&mutex_); stopping_=true; ready_.wakeOne(); }
        wait();
    }
    QString error() { QMutexLocker lock(&mutex_); return error_; }
    qint64 bytes() { QMutexLocker lock(&mutex_); return bytes_; }
protected:
    void run() override {
        QFile file(path_);
        if (!file.open(QIODevice::WriteOnly|QIODevice::NewOnly)) {
            QMutexLocker lock(&mutex_); error_=file.errorString(); return;
        }
        for (;;) {
            QByteArray batch;
            {
                QMutexLocker lock(&mutex_);
                if (!stopping_ && pending_.size()<65536) ready_.wait(&mutex_,250);
                if (stopping_ && pending_.isEmpty()) break;
                batch.swap(pending_);
            }
            if (batch.isEmpty()) continue;
            if (file.write(batch)!=batch.size() || !file.flush()) {
                QMutexLocker lock(&mutex_); error_=file.errorString(); return;
            }
            QMutexLocker lock(&mutex_);
            bytes_+=batch.size();
        }
    }
private:
    QString path_, error_;
    QByteArray pending_;
    QMutex mutex_;
    QWaitCondition ready_;
    qint64 bytes_=0;
    bool stopping_=true;
};
