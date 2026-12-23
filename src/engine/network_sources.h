#pragma once

#include "engine/source_settings.h"

#include <QTcpSocket>
#include <QUdpSocket>

namespace ds {

class TcpSource final : public Source {
    Q_OBJECT

public:
    explicit TcpSource(TcpSettings settings);
    void open() override;
    void close() override;

private:
    bool writeBytes(const QByteArray& bytes) override;
    void readAll();

    TcpSettings m_settings;
    QTcpSocket m_socket;
};

class UdpSource final : public Source {
    Q_OBJECT

public:
    explicit UdpSource(UdpSettings settings);
    void open() override;
    void close() override;
    [[nodiscard]] quint16 localPort() const { return m_socket.localPort(); }

private:
    bool writeBytes(const QByteArray& bytes) override;
    void readAll();

    UdpSettings m_settings;
    QUdpSocket m_socket;
    QHostAddress m_peer;
    quint16 m_peerPort = 0;
};

} // namespace ds
