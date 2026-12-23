#include "engine/network_sources.h"

#include <QNetworkDatagram>

namespace ds {

namespace {
constexpr qint64 kReadBuffer = qint64{1024} * 1024;
}

TcpSource::TcpSource(TcpSettings settings) : m_settings(std::move(settings)) {
    // With a full buffer the system slows the sender down, so memory stays limited.
    m_socket.setReadBufferSize(kReadBuffer);
    connect(&m_socket, &QTcpSocket::connected, this, [this] {
        m_socket.setSocketOption(QAbstractSocket::LowDelayOption, 1);
        m_socket.setSocketOption(QAbstractSocket::KeepAliveOption, 1);
        emit opened();
    });
    connect(&m_socket, &QTcpSocket::readyRead, this, &TcpSource::readAll);
    connect(&m_socket, &QTcpSocket::bytesWritten, this, &TcpSource::bytesWritten);
    connect(
        &m_socket, &QTcpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError error) {
            readAll(); // the last bytes before the end are still good
            if (error == QAbstractSocket::RemoteHostClosedError) {
                fail(Message(QT_TRANSLATE_NOOP("Link", "The other side closed the connection")));
            } else {
                fail(systemMessage(m_socket.errorString()));
            }
        });
}

void TcpSource::open() {
    m_socket.connectToHost(m_settings.host, m_settings.port);
}

void TcpSource::close() {
    m_socket.disconnect(this);
    m_socket.abort();
}

bool TcpSource::writeBytes(const QByteArray& bytes) {
    return m_socket.write(bytes) == bytes.size();
}

void TcpSource::readAll() {
    const QByteArray bytes = m_socket.readAll();
    if (!bytes.isEmpty()) {
        emit received(bytes);
    }
}

UdpSource::UdpSource(UdpSettings settings) : m_settings(std::move(settings)) {
    connect(&m_socket, &QUdpSocket::readyRead, this, &UdpSource::readAll);
}

void UdpSource::open() {
    if (!m_settings.host.isEmpty()) {
        const bool local = m_settings.host == QLatin1String("localhost");
        m_peer = local ? QHostAddress(QHostAddress::LocalHost) : QHostAddress(m_settings.host);
        m_peerPort = m_settings.port;
        if (m_peer.isNull()) {
            fail(Message(QT_TRANSLATE_NOOP("Link", "\"%1\" is not an IP address"),
                         {m_settings.host.toStdString()}));
            return;
        }
    }
    if (!m_socket.bind(QHostAddress::AnyIPv4, m_settings.listenPort)) {
        fail(systemMessage(m_socket.errorString()));
        return;
    }
    m_socket.setSocketOption(QAbstractSocket::ReceiveBufferSizeSocketOption, kReadBuffer);
    emit opened();
}

void UdpSource::close() {
    m_socket.disconnect(this);
    m_socket.close();
}

bool UdpSource::writeBytes(const QByteArray& bytes) {
    // A datagram goes out whole or not at all. An error is not the end of the "connection":
    // the device may simply be off at the moment.
    if (m_peer.isNull() || m_socket.writeDatagram(bytes, m_peer, m_peerPort) != bytes.size()) {
        return false;
    }
    bytesWritten(bytes.size());
    return true;
}

void UdpSource::readAll() {
    while (m_socket.hasPendingDatagrams()) {
        const QNetworkDatagram datagram = m_socket.receiveDatagram();
        if (datagram.data().isEmpty()) {
            continue;
        }
        if (m_settings.host.isEmpty()) {
            m_peer = datagram.senderAddress();
            m_peerPort = static_cast<quint16>(datagram.senderPort());
        }
        emit received(datagram.data());
    }
}

} // namespace ds
