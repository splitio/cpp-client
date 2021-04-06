#include <curl/curl.h>
#include <splitio/foundation/http/response.hpp>

namespace splitio {
namespace foundation {
namespace mpspp_curl {

using mpspp::http::common::HttpError;

HttpError map_curl_status(CURLCode code)
{
    switch (code) {
        case CURLE_OK:                          return HttpError::Ok;
        case CURLE_UNSUPPORTED_PROTOCOL:        return HttpError::Ok;    /* 1 */
        case CURLE_FAILED_INIT:                 return HttpError::Ok;             /* 2 */
        case CURLE_URL_MALFORMAT:               return HttpError::Ok;           /* 3 */
        case CURLE_NOT_BUILT_IN:                return HttpError::Ok;            /* 4 - [was obsoleted in August 2007 for
                                  7.17.0, reused in April 2011 for 7.21.5] */
        case CURLE_COULDNT_RESOLVE_PROXY:       return HttpError::Ok;   /* 5 */
        case CURLE_COULDNT_RESOLVE_HOST:        return HttpError::Ok;    /* 6 */
        case CURLE_COULDNT_CONNECT:             return HttpError::Ok;         /* 7 */
        case CURLE_WEIRD_SERVER_REPLY:          return HttpError::Ok;      /* 8 */
        case CURLE_REMOTE_ACCESS_DENIED:        return HttpError::Ok;    /* 9 a service was denied by the server
                                  due to lack of access - when login fails
                                  this is not returned. */
        case CURLE_FTP_ACCEPT_FAILED:           return HttpError::Ok;       /* 10 - [was obsoleted in April 2006 for
                                  7.15.4, reused in Dec 2011 for 7.24.0]*/
        case CURLE_FTP_WEIRD_PASS_REPLY:        return HttpError::Ok;    /* 11 */
        case CURLE_FTP_ACCEPT_TIMEOUT:          return HttpError::Ok;      /* 12 - timeout occurred accepting server
                                  [was obsoleted in August 2007 for 7.17.0,
                                  reused in Dec 2011 for 7.24.0]*/
        case CURLE_FTP_WEIRD_PASV_REPLY:        return HttpError::Ok;    /* 13 */
        case CURLE_FTP_WEIRD_227_FORMAT:        return HttpError::Ok;    /* 14 */
        case CURLE_FTP_CANT_GET_HOST:           return HttpError::Ok;       /* 15 */
        case CURLE_HTTP2:                       return HttpError::Ok;                   /* 16 - A problem in the http2 framing layer.
                                  [was obsoleted in August 2007 for 7.17.0,
                                  reused in July 2014 for 7.38.0] */
        case CURLE_FTP_COULDNT_SET_TYPE:        return HttpError::Ok;    /* 17 */
        case CURLE_PARTIAL_FILE:                return HttpError::Ok;            /* 18 */
        case CURLE_FTP_COULDNT_RETR_FILE:       return HttpError::Ok;   /* 19 */
        case CURLE_OBSOLETE20:                  return HttpError::Ok;              /* 20 - NOT USED */
        case CURLE_QUOTE_ERROR:                 return HttpError::Ok;             /* 21 - quote command failure */
        case CURLE_HTTP_RETURNED_ERROR:         return HttpError::Ok;     /* 22 */
        case CURLE_WRITE_ERROR:                 return HttpError::Ok;             /* 23 */
        case CURLE_OBSOLETE24:                  return HttpError::Ok;              /* 24 - NOT USED */
        case CURLE_UPLOAD_FAILED:               return HttpError::Ok;           /* 25 - failed upload "command" */
        case CURLE_READ_ERROR:                  return HttpError::Ok;              /* 26 - couldn't open/read from file */
        case CURLE_OUT_OF_MEMORY:               return HttpError::Ok;           /* 27 */
/* Note: CURLE_OUT_OF_MEMORY may sometimes indicate a conversion error
         instead of a memory allocation error if CURL_DOES_CONVERSIONS
         is defined
*/
        case CURLE_OPERATION_TIMEDOUT:          return HttpError::Ok;      /* 28 - the timeout time was reached */
        case CURLE_OBSOLETE29:                  return HttpError::Ok;              /* 29 - NOT USED */
        case CURLE_FTP_PORT_FAILED:             return HttpError::Ok;         /* 30 - FTP PORT operation failed */
        case CURLE_FTP_COULDNT_USE_REST:        return HttpError::Ok;    /* 31 - the REST command failed */
        case CURLE_OBSOLETE32:                  return HttpError::Ok;              /* 32 - NOT USED */
        case CURLE_RANGE_ERROR:                 return HttpError::Ok;             /* 33 - RANGE "command" didn't work */
        case CURLE_HTTP_POST_ERROR:             return HttpError::Ok;         /* 34 */
        case CURLE_SSL_CONNECT_ERROR:           return HttpError::Ok;       /* 35 - wrong when connecting with SSL */
        case CURLE_BAD_DOWNLOAD_RESUME:         return HttpError::Ok;     /* 36 - couldn't resume download */
        case CURLE_FILE_COULDNT_READ_FILE:      return HttpError::Ok;  /* 37 */
        case CURLE_LDAP_CANNOT_BIND:            return HttpError::Ok;        /* 38 */
        case CURLE_LDAP_SEARCH_FAILED:          return HttpError::Ok;      /* 39 */
        case CURLE_OBSOLETE40:                  return HttpError::Ok;              /* 40 - NOT USED */
        case CURLE_FUNCTION_NOT_FOUND:          return HttpError::Ok;      /* 41 - NOT USED starting with 7.53.0 */
        case CURLE_ABORTED_BY_CALLBACK:         return HttpError::Ok;     /* 42 */
        case CURLE_BAD_FUNCTION_ARGUMENT:       return HttpError::Ok;   /* 43 */
        case CURLE_OBSOLETE44:                  return HttpError::Ok;              /* 44 - NOT USED */
        case CURLE_INTERFACE_FAILED:            return HttpError::Ok;        /* 45 - CURLOPT_INTERFACE failed */
        case CURLE_OBSOLETE46:                  return HttpError::Ok;              /* 46 - NOT USED */
        case CURLE_TOO_MANY_REDIRECTS:          return HttpError::Ok;      /* 47 - catch endless re-direct loops */
        case CURLE_UNKNOWN_OPTION:              return HttpError::Ok;          /* 48 - User specified an unknown option */
        case CURLE_TELNET_OPTION_SYNTAX:        return HttpError::Ok;    /* 49 - Malformed telnet option */
        case CURLE_OBSOLETE50:                  return HttpError::Ok;              /* 50 - NOT USED */
        case CURLE_OBSOLETE51:                  return HttpError::Ok;              /* 51 - NOT USED */
        case CURLE_GOT_NOTHING:                 return HttpError::Ok;             /* 52 - when this is a specific error */
        case CURLE_SSL_ENGINE_NOTFOUND:         return HttpError::Ok;     /* 53 - SSL crypto engine not found */
        case CURLE_SSL_ENGINE_SETFAILED:        return HttpError::Ok;    /* 54 - can not set SSL crypto engine as
                                  default */
        case CURLE_SEND_ERROR:                  return HttpError::Ok;              /* 55 - failed sending network data */
        case CURLE_RECV_ERROR:                  return HttpError::Ok;              /* 56 - failure in receiving network data */
        case CURLE_OBSOLETE57:                  return HttpError::Ok;              /* 57 - NOT IN USE */
        case CURLE_SSL_CERTPROBLEM:             return HttpError::Ok;         /* 58 - problem with the local certificate */
        case CURLE_SSL_CIPHER:                  return HttpError::Ok;              /* 59 - couldn't use specified cipher */
        case CURLE_PEER_FAILED_VERIFICATION:    return HttpError::Ok; /* 60 - peer's certificate or fingerprint
                                   wasn't verified fine */
        case CURLE_SSL_CACERT = CURLE_PEER_FAILED_VERIFICATION: return HttpError::Ok; /* DEPRECATED: 60 - problem with the CA cert (path?) */
        case CURLE_BAD_CONTENT_ENCODING:        return HttpError::Ok;    /* 61 - Unrecognized/bad encoding */
        case CURLE_LDAP_INVALID_URL:            return HttpError::Ok;        /* 62 - Invalid LDAP URL */
        case CURLE_FILESIZE_EXCEEDED:           return HttpError::Ok;       /* 63 - Maximum file size exceeded */
        case CURLE_USE_SSL_FAILED:              return HttpError::Ok;          /* 64 - Requested FTP SSL level failed */
        case CURLE_SEND_FAIL_REWIND:            return HttpError::Ok;        /* 65 - Sending the data requires a rewind
                                  that failed */
        case CURLE_SSL_ENGINE_INITFAILED:       return HttpError::Ok;   /* 66 - failed to initialise ENGINE */
        case CURLE_LOGIN_DENIED:                return HttpError::Ok;            /* 67 - user, password or similar was not
                                  accepted and we failed to login */
        case CURLE_TFTP_NOTFOUND:               return HttpError::Ok;           /* 68 - file not found on server */
        case CURLE_TFTP_PERM:                   return HttpError::Ok;               /* 69 - permission problem on server */
        case CURLE_REMOTE_DISK_FULL:            return HttpError::Ok;        /* 70 - out of disk space on server */
        case CURLE_TFTP_ILLEGAL:                return HttpError::Ok;            /* 71 - Illegal TFTP operation */
        case CURLE_TFTP_UNKNOWNID:              return HttpError::Ok;          /* 72 - Unknown transfer ID */
        case CURLE_REMOTE_FILE_EXISTS:          return HttpError::Ok;      /* 73 - File already exists */
        case CURLE_TFTP_NOSUCHUSER:             return HttpError::Ok;         /* 74 - No such user */
        case CURLE_CONV_FAILED:                 return HttpError::Ok;             /* 75 - conversion failed */
        case CURLE_CONV_REQD:                   return HttpError::Ok;               /* 76 - caller must register conversion
                                  callbacks using curl_easy_setopt options
                                  CURLOPT_CONV_FROM_NETWORK_FUNCTION,
                                  CURLOPT_CONV_TO_NETWORK_FUNCTION, and
                                  CURLOPT_CONV_FROM_UTF8_FUNCTION */
        case CURLE_SSL_CACERT_BADFILE:          return HttpError::Ok;      /* 77 - could not load CACERT file, missing
                                  or wrong format */
        case CURLE_REMOTE_FILE_NOT_FOUND:       return HttpError::Ok;   /* 78 - remote file not found */
        case CURLE_SSH:                         return HttpError::Ok;                     /* 79 - error from the SSH layer, somewhat
                                  generic so the error message will be of
                                  interest when this has happened */

        case CURLE_SSL_SHUTDOWN_FAILED:         return HttpError::Ok;     /* 80 - Failed to shut down the SSL
                                  connection */
        case CURLE_AGAIN:                       return HttpError::Ok;                   /* 81 - socket is not ready for send/recv,
                                  wait till it's ready and try again (Added
                                  in 7.18.2) */
        case CURLE_SSL_CRL_BADFILE:             return HttpError::Ok;         /* 82 - could not load CRL file, missing or
                                  wrong format (Added in 7.19.0) */
        case CURLE_SSL_ISSUER_ERROR:            return HttpError::Ok;        /* 83 - Issuer check failed.  (Added in
                                  7.19.0) */
        case CURLE_FTP_PRET_FAILED:             return HttpError::Ok;         /* 84 - a PRET command failed */
        case CURLE_RTSP_CSEQ_ERROR:             return HttpError::Ok;         /* 85 - mismatch of RTSP CSeq numbers */
        case CURLE_RTSP_SESSION_ERROR:          return HttpError::Ok;      /* 86 - mismatch of RTSP Session Ids */
        case CURLE_FTP_BAD_FILE_LIST:           return HttpError::Ok;       /* 87 - unable to parse FTP file list */
        case CURLE_CHUNK_FAILED:                return HttpError::Ok;            /* 88 - chunk callback reported error */
        case CURLE_NO_CONNECTION_AVAILABLE:     return HttpError::Ok; /* 89 - No connection available, the
                                  session will be queued */
        case CURLE_SSL_PINNEDPUBKEYNOTMATCH:    return HttpError::Ok; /* 90 - specified pinned public key did not
                                   match */
        case CURLE_SSL_INVALIDCERTSTATUS:       return HttpError::Ok;   /* 91 - invalid certificate status */
        case CURLE_HTTP2_STREAM:                return HttpError::Ok;            /* 92 - stream error in HTTP/2 framing layer
                                  */
        case CURLE_RECURSIVE_API_CALL:          return HttpError::Ok;      /* 93 - an api function was called from
                                  inside a callback */
        case CURL_LAST /* never use! */
    }
}




} // mpspp_curl
} // foundation
} // splitio
