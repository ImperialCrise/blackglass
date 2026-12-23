#include "linkwaker.h"
#include "settings/phrases.h"

#include <QNetworkReply>
#include <QUrl>

void LinkWaker::wake(const QString& link, const QString& mac)
{
    const QUrl url(QString(link).trimmed().replace("{mac}", mac), QUrl::StrictMode);
    if (!url.isValid() || url.host().isEmpty() || (url.scheme() != "http" && url.scheme() != "https")) {
        emit failed(phrase("The wake link is not valid. It has to start with http:// or https://."));
        return;
    }
    open(url, true);
}

// A webhook usually expects POST. Those that only know GET answer 405, or 404.
void LinkWaker::open(const QUrl& url, bool post)
{
    QNetworkRequest request(url);
    request.setTransferTimeout(8000);
    // The link may contain a secret code: it only goes to the chosen machine
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::SameOriginRedirectPolicy);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    QNetworkReply* reply = post ? m_Network.post(request, QByteArray("{}")) : m_Network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, url, post] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (post && (status == 404 || status == 405)) {
            open(url, false);
        }
        else if (status < 200 || status >= 300) {
            // Qt's error text contains the whole link: only the code is shown
            emit failed(phrase("The wake link answered with an error: %1").arg(status > 0 ? QString::number(status) : url.host()));
        }
    });
}
