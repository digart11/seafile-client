#include <QtGlobal>
#include <QtNetwork>
#include <QUrlQuery>

#include "utils/utils.h"
#include "api-client.h"
#include "api-error.h"

#include "api-request.h"
#include "connection-state.h"
#include <atomic>

SeafileApiRequest::SeafileApiRequest(const QUrl& url, Method method,
                                     const QString& token)
    : url_(url),
      method_(method),
      token_(token)
{
    api_client_ = new SeafileApiClient;
    connect(api_client_, &SeafileApiClient::requestSuccess, this, [this](QNetworkReply& reply) {
        connection_observation_pending_ = false;
        const int code = reply.attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        ConnectionState::observe(url_, token_, code >= 200 && code < 300
            ? ConnectionState::Succeeded : ConnectionState::OtherFailed, connection_request_id_);
    });
    connect(api_client_, SIGNAL(requestSuccess(QNetworkReply&)), this, SLOT(requestSuccess(QNetworkReply&)));
    connect(api_client_, SIGNAL(networkError(const QNetworkReply::NetworkError&, const QString&)),
            this, SLOT(onNetworkError(const QNetworkReply::NetworkError&, const QString&)));
    connect(api_client_, SIGNAL(requestFailed(int)), this, SLOT(onHttpError(int)));
}

SeafileApiRequest::~SeafileApiRequest()
{
    cancel();
    if (api_client_) {
        api_client_->deleteLater();
        api_client_ = nullptr;
    }
}

void SeafileApiRequest::cancel()
{
    if (connection_observation_pending_)
        ConnectionState::observe(url_, token_, ConnectionState::Cancelled, connection_request_id_);
    connection_observation_pending_ = false;
    if (api_client_) {
        disconnect(api_client_, nullptr, this, nullptr);
        api_client_->cancel();
    }
}

void SeafileApiRequest::setUrlParam(const QString& name, const QString& value)
{
    params_[name] = value;
}

void SeafileApiRequest::setFormParam(const QString& name, const QString& value)
{
    if (method_ != METHOD_PUT && method_ != METHOD_POST) {
        qWarning("warning: calling setFormParam on a request with method %d\n", method_);
    }
    form_params_[name] = value;
}

void SeafileApiRequest::setRequestBody(const QByteArray& content)
{
    if (method_ != METHOD_PUT && method_ != METHOD_POST && method_ != METHOD_DELETE) {
        qWarning("warning: calling setRequestBody on a request with method %d\n", method_);
    }
    post_data_ = content;
}

void SeafileApiRequest::setUseCache(bool use_cache)
{
    api_client_->setUseCache(use_cache);
}

void SeafileApiRequest::setHeader(const QString& key, const QString& value)
{
    api_client_->setHeader(key, value);
}

void SeafileApiRequest::send()
{
    if (connection_observation_pending_) return;
    static std::atomic<quint64> sequence{0};
    connection_request_id_ = ++sequence;
    ConnectionState::observe(url_, token_, ConnectionState::Started, connection_request_id_, fresh_connection_evidence_);
    connection_observation_pending_ = !token_.isEmpty();
    if (token_.size() > 0) {
        api_client_->setToken(token_);
    }

    if (!params_.isEmpty()) {
        url_ = ::includeQueryParams(url_, params_);
    }

    QByteArray post_data;

    switch (method_) {
    case METHOD_GET:
        api_client_->get(url_);
        break;
    case METHOD_DELETE:
        api_client_->deleteResource(url_, post_data_);
        break;
    case METHOD_POST:
    case METHOD_PUT:
        if (!post_data_.isEmpty()) {
            api_client_->post(url_, post_data_, method_ == METHOD_PUT);
        } else {
            post_data = ::buildFormData(form_params_);
            api_client_->post(url_, post_data, method_ == METHOD_PUT);
        }
        break;
    default:
        qWarning("unknown method %d\n", method_);
        return;
    }

    post_data_.clear();
}

void SeafileApiRequest::onHttpError(int code)
{
    connection_observation_pending_ = false;
    ConnectionState::observe(url_, token_, code == 401
        ? ConnectionState::AuthenticationFailed : ConnectionState::OtherFailed, connection_request_id_);
    emit failed(ApiError::fromHttpError(code));
}

void SeafileApiRequest::onNetworkError(const QNetworkReply::NetworkError& error, const QString& error_string)
{
    connection_observation_pending_ = false;
    ConnectionState::observe(url_, token_, ConnectionEvidence::networkResult(error, api_client_->deliberatelyAborted()),
                             connection_request_id_);
    emit failed(ApiError::fromNetworkError(error, error_string));
}


json_t* SeafileApiRequest::parseJSON(QNetworkReply &reply, json_error_t *error)
{
    QByteArray raw = reply.readAll();
    //qWarning("\n%s\n", raw.data());
    json_t *root = json_loads(raw.data(), 0, error);
    return root;
}

const QNetworkReply* SeafileApiRequest::reply() const
{
    return api_client_->reply();
}

const QByteArray SeafileApiRequest::replyBody() const
{
    return api_client_->replyBody();
}
