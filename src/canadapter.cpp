#include "canadapter.h"
#include <QDateTime>
#include <QElapsedTimer>
#include <QCoreApplication>
#include <QDir>
#include <cstring>

CanAdapter::CanAdapter(QObject *parent) : QThread(parent)
{
    qRegisterMetaType<QVector<CanFrame>>("QVector<CanFrame>");
}

CanAdapter::~CanAdapter() { close(); }

bool CanAdapter::open(int deviceType, int deviceIndex, int channel, int baudKbps, QString *error)
{
    close();
    // USBCAN-II (VCI_USBCAN2=4) provides CAN 1/2 (driver indices 0/1).
    if (deviceType != 4 || deviceIndex < 0 || deviceIndex > 2 ||
        channel < 0 || channel > 1) {
        if (error) *error = QStringLiteral("USBCAN-II 设备类型、编号或通道无效");
        return false;
    }
#ifndef Q_OS_WIN
    if (error) *error = QStringLiteral("ControlCAN.dll 仅支持 Windows");
    return false;
#else
    library_.setFileName(QDir(QCoreApplication::applicationDirPath())
                         .filePath(QStringLiteral("ControlCAN.dll")));
    if (!library_.load()) {
        if (error) *error = library_.errorString();
        return false;
    }
    openFn_ = reinterpret_cast<OpenFn>(library_.resolve("VCI_OpenDevice"));
    closeFn_ = reinterpret_cast<CloseFn>(library_.resolve("VCI_CloseDevice"));
    initFn_ = reinterpret_cast<InitFn>(library_.resolve("VCI_InitCAN"));
    startFn_ = reinterpret_cast<StartFn>(library_.resolve("VCI_StartCAN"));
    receiveFn_ = reinterpret_cast<ReceiveFn>(library_.resolve("VCI_Receive"));
    transmitFn_ = reinterpret_cast<TransmitFn>(library_.resolve("VCI_Transmit"));
    if (!openFn_ || !closeFn_ || !initFn_ || !startFn_ || !receiveFn_ || !transmitFn_) {
        if (error) *error = QStringLiteral("ControlCAN.dll 缺少 VCI_* 导出函数");
        library_.unload();
        return false;
    }
    deviceType_ = quint32(deviceType);
    deviceIndex_ = quint32(deviceIndex);
    channel_ = quint32(channel);
    if (openFn_(deviceType_, deviceIndex_, 0) != 1) {
        if (error) *error = QStringLiteral("VCI_OpenDevice 失败");
        library_.unload();
        return false;
    }
    InitConfig cfg{};
    cfg.accCode = 0;
    cfg.accMask = 0xFFFFFFFFu;
    cfg.filter = 1;
    if (baudKbps == 250) {
        cfg.timing0 = 0x01;
        cfg.timing1 = 0x1C;
    } else if (baudKbps == 500) {
        cfg.timing0 = 0x00;
        cfg.timing1 = 0x1C;
    } else {
        closeFn_(deviceType_, deviceIndex_);
        library_.unload();
        if (error) *error = QStringLiteral("不支持的CAN波特率");
        return false;
    }
    cfg.mode = 0; // normal receiving mode
    if (initFn_(deviceType_, deviceIndex_, channel_, &cfg) != 1 ||
        startFn_(deviceType_, deviceIndex_, channel_) != 1) {
        closeFn_(deviceType_, deviceIndex_);
        library_.unload();
        if (error) *error = QStringLiteral("CAN 初始化或启动失败，请检查通道与波特率");
        return false;
    }
    ++session_;
    opened_ = true;
    stopped_ = false;
    start();
    return true;
#endif
}


bool CanAdapter::send(const CanFrame &frame, QString *error)
{
#ifndef Q_OS_WIN
    Q_UNUSED(frame);
    if(error)*error=QStringLiteral("ControlCAN.dll 仅支持 Windows");
    return false;
#else
    if(!opened_||!transmitFn_){if(error)*error=QStringLiteral("CAN 设备未连接");return false;}
    if(frame.data.size()>8||(frame.extended?frame.id>0x1FFFFFFFu:frame.id>0x7FFu)){
        if(error)*error=QStringLiteral("CAN 帧 ID 或数据长度超出范围");return false;
    }
    CanObject object{};object.id=frame.id;object.sendType=0;
    object.remoteFlag=frame.remote?1:0;object.externFlag=frame.extended?1:0;
    object.dataLen=quint8(frame.remote?0:frame.data.size());
    if(!frame.remote&&!frame.data.isEmpty())memcpy(object.data,frame.data.constData(),size_t(frame.data.size()));
    const quint32 sent=transmitFn_(deviceType_,deviceIndex_,channel_,&object,1);
    if(sent!=1){if(error)*error=QStringLiteral("VCI_Transmit 发送失败，返回值：%1").arg(sent);return false;}
    return true;
#endif
}

void CanAdapter::close()
{
    stopped_ = true;
    if (isRunning()) wait();
#ifdef Q_OS_WIN
    if (opened_ && closeFn_)
        closeFn_(deviceType_, deviceIndex_);
#endif
    opened_ = false;
    if (library_.isLoaded()) library_.unload();
}

void CanAdapter::run()
{
#ifdef Q_OS_WIN
    while (!stopped_) {
        CanObject buffer[256]{};
        const quint32 count = receiveFn_(deviceType_, deviceIndex_, channel_, buffer, 256, 0);
        if (count > 0 && count <= 256) {
            QVector<CanFrame> frames;
            QElapsedTimer arrival;
            arrival.start();
            const auto wall=QDateTime::currentMSecsSinceEpoch();
            frames.reserve(int(count));
            for (quint32 i = 0; i < count; ++i) {
                const CanObject &v = buffer[i];
                if (v.dataLen > 8)
                    continue;
                CanFrame f;
                f.id = v.id;
                f.session=session_;
                f.dlc=v.dataLen;
                f.wallMs=wall;
                f.receivedMs=arrival.msecsSinceReference();
                if (v.timeFlag==1) f.hardwareTick=v.timestamp;
                f.extended = v.externFlag == 1;
                f.remote = v.remoteFlag == 1;
                f.data = f.remote ? QByteArray()
                                  : QByteArray(reinterpret_cast<const char *>(v.data), int(v.dataLen));
                frames.push_back(f);
            }
            if (!frames.isEmpty()) emit framesReceived(frames);
        }
        msleep(20);
    }
#endif
}
