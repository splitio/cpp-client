#include <splitio/foundation/mpspp_curl/errormap.hpp>

namespace splitio {
namespace foundation {
namespace mpspp_curl {

http::Error map_curl_status(CURLcode code)
{
    switch (code) {
        case CURLE_OK:                          return http::Error::Ok;
        case CURLE_UNSUPPORTED_PROTOCOL:        return http::Error::UnsupportedProtocol;    
        case CURLE_URL_MALFORMAT:               return http::Error::MalformedUrl;           
        case CURLE_COULDNT_RESOLVE_PROXY:       return http::Error::ProxyResolutionFailed;   
        case CURLE_COULDNT_RESOLVE_HOST:        return http::Error::HostResolutionFailed;    
        case CURLE_COULDNT_CONNECT:             return http::Error::ConnectionFailed;         
        case CURLE_WEIRD_SERVER_REPLY:          return http::Error::UnknownServerReply;      
        case CURLE_REMOTE_ACCESS_DENIED:        return http::Error::AccessDenied;    
        case CURLE_HTTP2:                       return http::Error::Http2Error;                   
        case CURLE_PARTIAL_FILE:                return http::Error::ContentLengthMismatch;            
        case CURLE_HTTP_RETURNED_ERROR:         return http::Error::UnsuccessfulStatus;     
        case CURLE_OUT_OF_MEMORY:               return http::Error::OutOfMemory;           
        case CURLE_OPERATION_TIMEDOUT:          return http::Error::Timeout;      
        case CURLE_RANGE_ERROR:                 return http::Error::RangeRequestNotSupported;             
        case CURLE_SSL_CONNECT_ERROR:           return http::Error::SslConnectError;       
        case CURLE_LDAP_CANNOT_BIND:            return http::Error::LdapBindFailure;        
        case CURLE_LDAP_SEARCH_FAILED:          return http::Error::LdapSearchFailure;      
        case CURLE_TOO_MANY_REDIRECTS:          return http::Error::TooManyRedirects;      
        case CURLE_GOT_NOTHING:                 return http::Error::NoResponseFromServer;             
        case CURLE_SSL_ENGINE_NOTFOUND:
        case CURLE_SSL_ENGINE_SETFAILED:
        case CURLE_SSL_ENGINE_INITFAILED:
            return http::Error::SslEngineError;   
        case CURLE_SEND_ERROR:                  return http::Error::SendFailed;              
        case CURLE_RECV_ERROR:                  return http::Error::RecvFailed;              
        case CURLE_SSL_CERTPROBLEM:             return http::Error::SslLocalCertificateError;         
        case CURLE_SSL_CIPHER:                  return http::Error::SslCipherError;              
        case CURLE_PEER_FAILED_VERIFICATION:    return http::Error::SslServerCertificateValidationFailed; 
        case CURLE_BAD_CONTENT_ENCODING:        return http::Error::BadContentEncoding;    
        case CURLE_LDAP_INVALID_URL:            return http::Error::LdapInvalidUrl;        
        case CURLE_FILESIZE_EXCEEDED:           return http::Error::FileSizeExceeded;       
        case CURLE_LOGIN_DENIED:                return http::Error::LoginFailed;          
        case CURLE_SSL_CACERT_BADFILE:          return http::Error::SslCertificateFileError;
        case CURLE_SSL_SHUTDOWN_FAILED:         return http::Error::SslEgineError;
        case CURLE_SSL_CRL_BADFILE:             return http::Error::BadCrlFile;
        case CURLE_SSL_ISSUER_ERROR:            return http::Error::SslIssuerError;
        case CURLE_NO_CONNECTION_AVAILABLE:     return http::Error::NoConnectionAvailable; 
        case CURLE_SSL_PINNEDPUBKEYNOTMATCH:    return http::Error::SslPubkeyMismatch; 
        case CURLE_SSL_INVALIDCERTSTATUS:       return http::Error::SslInvalidCertificateStatus;   
        case CURLE_HTTP2_STREAM:                return http::Error::Http2StreamError;            
        default:                                return http::Error::InternalError;
    }
}

} // namespace mpspp_curl
} // namespace foundation
} // namespace splitio
