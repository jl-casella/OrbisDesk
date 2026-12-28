/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Schannel's Unix side on Mbed TLS for the console (tools/build-unixlibs-ps4.py, secur32.so).
 *
 * 07.21 (GTA IV's Rockstar helper, run-0853 and process-p014/wine-child-27953947.jsonl): the console's Wine has
 * no GnuTLS, so secur32 logged "no schannel support" and every HTTPS request through WinHTTP, WinINet or
 * Schannel failed in every Windows program ("ticket mint failed: http"). OrbisDesk's own clients (Steam, Epic,
 * GOG) use curl with Mbed TLS natively; this gives Wine's Schannel the same library.
 *
 * The calls, their parameters and the buffer walk are those of dlls/secur32/schannel_gnutls.c (the pinned Wine),
 * with Mbed TLS 3.6 underneath: the SecBuffer walk feeds mbedtls_ssl_set_bio's callbacks as it feeds GnuTLS's
 * pull and push functions, WANT_READ/WANT_WRITE stand for GNUTLS_E_AGAIN. As with GnuTLS in Wine, the
 * certificate is not verified here: WinHTTP and WinINet ask for ISC_REQ_MANUAL_CRED_VALIDATION and check the
 * chain through crypt32 (whose roots include C:\orbis\steam\cacert.pem, tools/build-unixlibs-ps4.py 05.58).
 * Client only: TLS 1.2 and 1.3 (Mbed TLS has no SSL 3, TLS 1.0 or 1.1), no DTLS, no server credentials.
 * The WoW64 thunks are Wine's own, appended from schannel_gnutls.c when the library is built. */
#if 0
#pragma makedep unix
#endif

#include "config.h"

#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>

#include <mbedtls/ssl.h>
#include <mbedtls/ssl_ciphersuites.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>

#include "ntstatus.h"
#include "windef.h"
#include "winbase.h"
#include "winternl.h"
#include "bcrypt.h"
#include "sspi.h"
#include "secur32_priv.h"

#include "wine/unixlib.h"
#include "wine/debug.h"

WINE_DEFAULT_DEBUG_CHANNEL(secur32);

/* Mbed TLS's entropy hook (MBEDTLS_ENTROPY_HARDWARE_ALT, native/steam/mbedtls_user_config.h): /dev/urandom, read
 * whole; a short or failed read is an error, never made-up bytes. */
int mbedtls_hardware_poll( void *data, unsigned char *output, size_t len, size_t *olen )
{
    size_t done = 0;
    int fd;

    *olen = 0;
    if ((fd = open( "/dev/urandom", O_RDONLY )) < 0) return -1;
    while (done < len)
    {
        ssize_t got = read( fd, output + done, len - done );
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0)
        {
            close( fd );
            return -1;
        }
        done += got;
    }
    close( fd );
    *olen = len;
    return 0;
}

static mbedtls_entropy_context entropy;
static mbedtls_ctr_drbg_context drbg;
static BOOL ready;

static void log_error( const char *what, int err )
{
    char text[128];

    mbedtls_strerror( err, text, sizeof(text) );
    ERR( "PWTLS %s: -0x%04x %s\n", what, -err, text );
}

struct schan_buffers
{
    SIZE_T offset;
    SIZE_T limit;
    const SecBufferDesc *desc;
    int current_buffer_idx;
};

struct pw_session
{
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    /* Borrowed only for the duration of a Unix call, never between calls. */
    struct schan_buffers in;
    struct schan_buffers out;
    const char **alpn;      /* NULL-terminated, for mbedtls_ssl_conf_alpn_protocols */
    char *alpn_data;
};

static inline struct pw_session *session_from_handle( UINT64 handle )
{
    return (struct pw_session *)(ULONG_PTR)handle;
}

/* The SecBuffer walk, as in schannel_gnutls.c */
static void init_schan_buffers( struct schan_buffers *s, const PSecBufferDesc desc )
{
    s->offset = 0;
    s->limit = ~0UL;
    s->desc = desc;
    s->current_buffer_idx = -1;
}

static int get_next_buffer( struct schan_buffers *s )
{
    if (s->current_buffer_idx == -1)
        return s->desc->cBuffers ? 0 : -1;
    if (s->current_buffer_idx == s->desc->cBuffers - 1)
        return -1;
    return s->current_buffer_idx + 1;
}

static char *get_buffer( struct schan_buffers *s, SIZE_T *count )
{
    SIZE_T max_count;
    PSecBuffer buffer;

    if (!s->desc) return NULL;

    if (s->current_buffer_idx == -1)
    {
        int buffer_idx = get_next_buffer( s );
        if (buffer_idx == -1) return NULL;
        s->current_buffer_idx = buffer_idx;
    }

    buffer = &s->desc->pBuffers[s->current_buffer_idx];
    max_count = buffer->cbBuffer - s->offset;
    if (s->limit != ~0UL && s->limit < max_count)
        max_count = s->limit;

    while (!max_count)
    {
        int buffer_idx;

        buffer_idx = get_next_buffer( s );
        if (buffer_idx == -1) return NULL;
        s->current_buffer_idx = buffer_idx;
        s->offset = 0;
        buffer = &s->desc->pBuffers[buffer_idx];
        max_count = buffer->cbBuffer;
        if (s->limit != ~0UL && s->limit < max_count)
            max_count = s->limit;
    }

    if (*count > max_count)
        *count = max_count;
    if (s->limit != ~0UL)
        s->limit -= *count;

    return (char *)buffer->pvBuffer + s->offset;
}

/* mbedtls_ssl_set_bio's callbacks: GnuTLS's pull and push adapters */
static int recv_adapter( void *ctx, unsigned char *buf, size_t len )
{
    struct pw_session *session = ctx;
    SIZE_T count = len;
    char *b;

    if (!(b = get_buffer( &session->in, &count ))) return MBEDTLS_ERR_SSL_WANT_READ;
    memcpy( buf, b, count );
    session->in.offset += count;
    return count;
}

static int send_adapter( void *ctx, const unsigned char *buf, size_t len )
{
    struct pw_session *session = ctx;
    SIZE_T count = len;
    char *b;

    if (!(b = get_buffer( &session->out, &count ))) return MBEDTLS_ERR_SSL_WANT_WRITE;
    memcpy( b, buf, count );
    session->out.offset += count;
    return count;
}

static NTSTATUS schan_get_enabled_protocols( void *args )
{
    return ready ? SP_PROT_TLS1_2_CLIENT | SP_PROT_TLS1_3_CLIENT : 0;
}

static NTSTATUS schan_create_session( void *args )
{
    const struct create_session_params *params = args;
    schan_credentials *cred = params->cred;
    struct pw_session *session;
    BOOL tls12 = !!(cred->enabled_protocols & SP_PROT_TLS1_2_CLIENT);
    BOOL tls13 = !!(cred->enabled_protocols & SP_PROT_TLS1_3_CLIENT);
    int err;

    *params->session = 0;
    if (cred->credential_use == SECPKG_CRED_INBOUND || (cred->enabled_protocols & SP_PROT_DTLS1_X))
    {
        FIXME( "PWTLS no server or DTLS sessions (use %#x, protocols %#x)\n",
               (unsigned)cred->credential_use, (unsigned)cred->enabled_protocols );
        return STATUS_NOT_SUPPORTED;
    }
    if (!tls12 && !tls13)
    {
        ERR( "PWTLS no TLS 1.2 or 1.3 among the protocols asked for (%#x)\n", (unsigned)cred->enabled_protocols );
        return STATUS_INTERNAL_ERROR;
    }
    if (!(session = calloc( 1, sizeof(*session) ))) return STATUS_NO_MEMORY;

    mbedtls_ssl_init( &session->ssl );
    mbedtls_ssl_config_init( &session->conf );
    if ((err = mbedtls_ssl_config_defaults( &session->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
                                            MBEDTLS_SSL_PRESET_DEFAULT )))
    {
        log_error( "config defaults", err );
        goto fail;
    }
    /* as GnuTLS in Wine: the caller checks the certificate (ISC_REQ_MANUAL_CRED_VALIDATION, crypt32) */
    mbedtls_ssl_conf_authmode( &session->conf, MBEDTLS_SSL_VERIFY_NONE );
    mbedtls_ssl_conf_rng( &session->conf, mbedtls_ctr_drbg_random, &drbg );
    mbedtls_ssl_conf_min_tls_version( &session->conf, tls12 ? MBEDTLS_SSL_VERSION_TLS1_2 : MBEDTLS_SSL_VERSION_TLS1_3 );
    mbedtls_ssl_conf_max_tls_version( &session->conf, tls13 ? MBEDTLS_SSL_VERSION_TLS1_3 : MBEDTLS_SSL_VERSION_TLS1_2 );
    if ((err = mbedtls_ssl_setup( &session->ssl, &session->conf )))
    {
        log_error( "setup", err );
        goto fail;
    }
    mbedtls_ssl_set_bio( &session->ssl, session, send_adapter, recv_adapter, NULL );
    *params->session = (ULONG_PTR)session;
    return STATUS_SUCCESS;

fail:
    mbedtls_ssl_free( &session->ssl );
    mbedtls_ssl_config_free( &session->conf );
    free( session );
    return STATUS_INTERNAL_ERROR;
}

static NTSTATUS schan_dispose_session( void *args )
{
    const struct session_params *params = args;
    struct pw_session *session = session_from_handle( params->session );

    mbedtls_ssl_free( &session->ssl );
    mbedtls_ssl_config_free( &session->conf );
    free( session->alpn );
    free( session->alpn_data );
    free( session );
    return STATUS_SUCCESS;
}

static NTSTATUS schan_set_session_target( void *args )
{
    const struct set_session_target_params *params = args;
    struct pw_session *session = session_from_handle( params->session );
    int err;

    if ((err = mbedtls_ssl_set_hostname( &session->ssl, params->target ))) log_error( "server name", err );
    return STATUS_SUCCESS;
}

static NTSTATUS send_alert( struct pw_session *session, unsigned int type, unsigned int number )
{
    int err;

    if (type == TLS1_ALERT_WARNING && number == TLS1_ALERT_CLOSE_NOTIFY)
        err = mbedtls_ssl_close_notify( &session->ssl );
    else
        err = mbedtls_ssl_send_alert_message( &session->ssl,
                                              type == TLS1_ALERT_FATAL ? MBEDTLS_SSL_ALERT_LEVEL_FATAL
                                                                       : MBEDTLS_SSL_ALERT_LEVEL_WARNING, number );
    if (err && err != MBEDTLS_ERR_SSL_WANT_WRITE)
    {
        log_error( "alert", err );
        return SEC_E_INTERNAL_ERROR;
    }
    return SEC_E_OK;
}

static NTSTATUS schan_handshake( void *args )
{
    const struct handshake_params *params = args;
    struct pw_session *session = session_from_handle( params->session );
    NTSTATUS status;
    int err;

    init_schan_buffers( &session->in, params->input );
    session->in.limit = params->input_size;
    init_schan_buffers( &session->out, params->output );

    if (params->control_token)
    {
        status = send_alert( session, params->alert_type, params->alert_number );
        goto done;
    }

    err = mbedtls_ssl_handshake( &session->ssl );
    if (!err)
    {
        TRACE( "handshake completed: %s %s\n", mbedtls_ssl_get_version( &session->ssl ),
               mbedtls_ssl_get_ciphersuite( &session->ssl ) );
        status = SEC_E_OK;
    }
    else if (err == MBEDTLS_ERR_SSL_WANT_READ || err == MBEDTLS_ERR_SSL_WANT_WRITE)
        status = SEC_I_CONTINUE_NEEDED;
    else
    {
        log_error( "handshake", err );
        status = SEC_E_INTERNAL_ERROR;
    }

done:
    *params->input_offset = session->in.offset;
    *params->output_buffer_idx = session->out.current_buffer_idx;
    *params->output_offset = session->out.offset;
    init_schan_buffers( &session->in, NULL );
    init_schan_buffers( &session->out, NULL );
    return status;
}

/* The negotiated suite, from its Mbed TLS name (TLS-ECDHE-RSA-WITH-AES-128-GCM-SHA256, TLS1-3-AES-256-GCM-SHA384) */
static const char *suite_name( struct pw_session *session )
{
    const char *name = mbedtls_ssl_get_ciphersuite( &session->ssl );
    return name ? name : "";
}

static BOOL suite_has( struct pw_session *session, const char *part )
{
    return strstr( suite_name( session ), part ) != NULL;
}

static BOOL is_tls13( struct pw_session *session )
{
    return mbedtls_ssl_get_version_number( &session->ssl ) == MBEDTLS_SSL_VERSION_TLS1_3;
}

static ALG_ID cipher_algid( struct pw_session *session )
{
    if (suite_has( session, "AES-128" )) return CALG_AES_128;
    if (suite_has( session, "AES-256" )) return CALG_AES_256;
    if (suite_has( session, "3DES" )) return CALG_3DES;
    return 0;  /* ChaCha20, Camellia, ARIA: no CALG */
}

static DWORD cipher_bits( struct pw_session *session )
{
    if (suite_has( session, "128" )) return 128;
    if (suite_has( session, "256" ) || suite_has( session, "CHACHA20" )) return 256;
    if (suite_has( session, "3DES" )) return 168;
    return 0;
}

static ALG_ID hash_algid( struct pw_session *session )
{
    if (suite_has( session, "SHA384" )) return CALG_SHA_384;
    if (suite_has( session, "SHA256" )) return CALG_SHA_256;
    if (suite_has( session, "SHA" )) return CALG_SHA1;
    return 0;
}

static DWORD hash_bits( struct pw_session *session )
{
    if (suite_has( session, "SHA384" )) return 384;
    if (suite_has( session, "SHA256" )) return 256;
    if (suite_has( session, "SHA" )) return 160;
    return 0;
}

static ALG_ID exchange_algid( struct pw_session *session )
{
    if (is_tls13( session ) || suite_has( session, "ECDHE" )) return CALG_ECDH_EPHEM;
    if (suite_has( session, "DHE" )) return CALG_DH_EPHEM;
    if (suite_has( session, "RSA" )) return CALG_RSA_KEYX;
    return 0;
}

static DWORD protocol_flag( struct pw_session *session )
{
    switch (mbedtls_ssl_get_version_number( &session->ssl ))
    {
    case MBEDTLS_SSL_VERSION_TLS1_2: return SP_PROT_TLS1_2_CLIENT;
    case MBEDTLS_SSL_VERSION_TLS1_3: return SP_PROT_TLS1_3_CLIENT;
    default: return 0;
    }
}

static unsigned int block_size( struct pw_session *session )
{
    if (suite_has( session, "CHACHA20" )) return 1;
    if (suite_has( session, "3DES" )) return 8;
    return 16;
}

static NTSTATUS schan_get_session_cipher_block_size( void *args )
{
    const struct session_params *params = args;
    return block_size( session_from_handle( params->session ) );
}

static NTSTATUS schan_get_max_message_size( void *args )
{
    const struct session_params *params = args;
    struct pw_session *session = session_from_handle( params->session );
    int size = mbedtls_ssl_get_max_out_record_payload( &session->ssl );

    return size > 0 ? size : 16384;
}

static NTSTATUS schan_get_connection_info( void *args )
{
    const struct get_connection_info_params *params = args;
    struct pw_session *session = session_from_handle( params->session );
    SecPkgContext_ConnectionInfo *info = params->info;

    info->dwProtocol = protocol_flag( session );
    info->aiCipher = cipher_algid( session );
    info->dwCipherStrength = cipher_bits( session );
    info->aiHash = hash_algid( session );
    info->dwHashStrength = hash_bits( session );
    info->aiExch = exchange_algid( session );
    info->dwExchStrength = 0;
    return SEC_E_OK;
}

static void put_wide( WCHAR *dst, const char *src )
{
    while ((*dst++ = (unsigned char)*src++));
}

static NTSTATUS schan_get_cipher_info( void *args )
{
    const struct get_cipher_info_params *params = args;
    struct pw_session *session = session_from_handle( params->session );
    SecPkgContext_CipherInfo *info = params->info;
    const char *cipher = cipher_algid( session ) ? "AES" : suite_has( session, "CHACHA20" ) ? "CHACHA20" : "";
    const char *hash = suite_has( session, "SHA384" ) ? "SHA384" : suite_has( session, "SHA256" ) ? "SHA256" : "SHA";
    const char *exchange = is_tls13( session ) || suite_has( session, "ECDHE" ) ? "ECDHE"
                         : suite_has( session, "DHE" ) ? "DHE" : "RSA";
    const char *certificate = suite_has( session, "ECDSA" ) ? "ECDSA" : "RSA";
    const char *mode = suite_has( session, "GCM" ) ? "GCM" : suite_has( session, "CCM" ) ? "CCM"
                     : suite_has( session, "CBC" ) ? "CBC" : suite_has( session, "POLY1305" ) ? "POLY1305" : "";
    char suite[64];

    info->dwProtocol = is_tls13( session ) ? 0x304 : 0x303;
    info->dwCipherSuite = 0;
    info->dwBaseCipherSuite = 0;
    put_wide( info->szCipher, cipher );
    info->dwCipherLen = cipher_bits( session );
    info->dwCipherBlockLen = block_size( session );
    put_wide( info->szHash, hash );
    info->dwHashLen = hash_bits( session );
    put_wide( info->szExchange, exchange );
    info->dwMinExchangeLen = 0;
    info->dwMaxExchangeLen = 65536;
    put_wide( info->szCertificate, certificate );
    info->dwKeyType = 0;
    snprintf( suite, sizeof(suite), "TLS_%s_%s_WITH_%s_%u_%s_%s", exchange, certificate, cipher,
              (unsigned)info->dwCipherLen, mode, hash );
    put_wide( info->szCipherSuite, suite );
    return SEC_E_OK;
}

static NTSTATUS schan_get_unique_channel_binding( void *args )
{
    /* tls-unique (RFC 5929) needs the first Finished message, which Mbed TLS does not expose */
    FIXME( "PWTLS no tls-unique channel binding\n" );
    return SEC_E_UNSUPPORTED_FUNCTION;
}

static NTSTATUS schan_get_key_signature_algorithm( void *args )
{
    const struct session_params *params = args;
    struct pw_session *session = session_from_handle( params->session );

    return suite_has( session, "ECDSA" ) ? CALG_ECDSA : CALG_RSA_SIGN;
}

static NTSTATUS schan_get_session_peer_certificate( void *args )
{
    const struct get_session_peer_certificate_params *params = args;
    struct pw_session *session = session_from_handle( params->session );
    const mbedtls_x509_crt *crt, *first = mbedtls_ssl_get_peer_cert( &session->ssl );
    unsigned int count = 0, size = 0;
    ULONG *sizes;
    BYTE *ptr;

    if (!first) return SEC_E_INTERNAL_ERROR;
    for (crt = first; crt && crt->raw.len; crt = crt->next)
    {
        count++;
        size += sizeof(*sizes) + crt->raw.len;
    }

    if (!params->buffer || *params->bufsize < size)
    {
        *params->bufsize = size;
        return SEC_E_BUFFER_TOO_SMALL;
    }
    sizes = (ULONG *)params->buffer;
    ptr = params->buffer + count * sizeof(*sizes);
    for (crt = first; crt && crt->raw.len; crt = crt->next)
    {
        *sizes++ = crt->raw.len;
        memcpy( ptr, crt->raw.p, crt->raw.len );
        ptr += crt->raw.len;
    }
    *params->bufsize = size;
    *params->retcount = count;
    return SEC_E_OK;
}

static NTSTATUS schan_send( void *args )
{
    const struct send_params *params = args;
    struct pw_session *session = session_from_handle( params->session );
    SSIZE_T total = 0;
    NTSTATUS status = SEC_E_OK;
    int ret;

    init_schan_buffers( &session->in, NULL );
    init_schan_buffers( &session->out, params->output );

    for (;;)
    {
        ret = mbedtls_ssl_write( &session->ssl, (const unsigned char *)params->buffer + total, params->length - total );
        if (ret >= 0)
        {
            total += ret;
            if (total == params->length) break;
        }
        else if (ret == MBEDTLS_ERR_SSL_WANT_WRITE)
        {
            SIZE_T count = 0;

            if (get_buffer( &session->out, &count )) continue;
            status = SEC_I_CONTINUE_NEEDED;
            goto done;
        }
        else if (ret == MBEDTLS_ERR_SSL_WANT_READ)
        {
            /* EncryptMessage has no input token to advance a handshake. */
            status = SEC_E_UNSUPPORTED_FUNCTION;
            goto done;
        }
        else
        {
            log_error( "send", ret );
            status = SEC_E_INTERNAL_ERROR;
            goto done;
        }
    }

    *params->output_buffer_idx = session->out.current_buffer_idx;
    *params->output_offset = session->out.offset;
done:
    init_schan_buffers( &session->in, NULL );
    init_schan_buffers( &session->out, NULL );
    return status;
}

static NTSTATUS schan_recv( void *args )
{
    const struct recv_params *params = args;
    struct pw_session *session = session_from_handle( params->session );
    size_t data_size = *params->length;
    size_t received = 0;
    NTSTATUS status = SEC_E_OK;
    int ret;

    init_schan_buffers( &session->in, params->input );
    session->in.limit = params->input_size;
    /* DecryptMessage has no output token. In particular, do not let an alert
     * generated by ssl_read reuse the previous handshake/EncryptMessage's
     * temporary output descriptor. Unsupported post-handshake writes fail
     * explicitly instead of corrupting old buffers or spinning on WANT_WRITE. */
    init_schan_buffers( &session->out, NULL );

    while (received < data_size)
    {
        ret = mbedtls_ssl_read( &session->ssl, (unsigned char *)params->buffer + received, data_size - received );

        if (ret > 0) received += ret;
        else if (!ret || ret == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) break;
        else if (ret == MBEDTLS_ERR_SSL_WANT_READ)
        {
            SIZE_T count = 0;

            if (!get_buffer( &session->in, &count )) break;
        }
        else if (ret == MBEDTLS_ERR_SSL_WANT_WRITE)
        {
            status = SEC_E_UNSUPPORTED_FUNCTION;
            break;
        }
#ifdef MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET
        else if (ret == MBEDTLS_ERR_SSL_RECEIVED_NEW_SESSION_TICKET) continue;  /* TLS 1.3, after the handshake */
#endif
        else
        {
            log_error( "receive", ret );
            status = SEC_E_INTERNAL_ERROR;
            break;
        }
    }

    *params->length = status == SEC_E_OK ? received : 0;
    init_schan_buffers( &session->in, NULL );
    init_schan_buffers( &session->out, NULL );
    return status;
}

static NTSTATUS schan_set_application_protocols( void *args )
{
    const struct set_application_protocols_params *params = args;
    struct pw_session *session = session_from_handle( params->session );
    unsigned int extension_len, extension, offset = 0, count = 0, i;
    unsigned short list_len;
    unsigned char *list;
    char *data;
    int err;

    if (sizeof(extension_len) > params->buflen) return STATUS_INVALID_PARAMETER;
    extension_len = *(unsigned int *)&params->buffer[offset];
    offset += sizeof(extension_len);
    if (offset + sizeof(extension) > params->buflen) return STATUS_INVALID_PARAMETER;
    extension = *(unsigned int *)&params->buffer[offset];
    if (extension != SecApplicationProtocolNegotiationExt_ALPN)
    {
        FIXME( "extension %u not supported\n", extension );
        return STATUS_NOT_SUPPORTED;
    }
    offset += sizeof(extension);
    if (offset + sizeof(list_len) > params->buflen) return STATUS_INVALID_PARAMETER;
    list_len = *(unsigned short *)&params->buffer[offset];
    offset += sizeof(list_len);
    if (offset + list_len > params->buflen) return STATUS_INVALID_PARAMETER;
    list = &params->buffer[offset];

    for (i = 0; i < list_len; i += 1 + list[i])
    {
        if (!list[i] || i + 1 + list[i] > list_len) return STATUS_INVALID_PARAMETER;
        count++;
    }
    if (!count) return STATUS_INVALID_PARAMETER;

    free( session->alpn );
    free( session->alpn_data );
    session->alpn = calloc( count + 1, sizeof(*session->alpn) );
    session->alpn_data = data = malloc( list_len + 1 );  /* each length byte becomes the previous name's NUL */
    if (!session->alpn || !data) return STATUS_NO_MEMORY;
    for (i = 0, count = 0; i < list_len; i += 1 + list[i])
    {
        memcpy( data, &list[i + 1], list[i] );
        data[list[i]] = 0;
        session->alpn[count++] = data;
        data += list[i] + 1;
    }
    session->alpn[count] = NULL;
    if ((err = mbedtls_ssl_conf_alpn_protocols( &session->conf, session->alpn ))) log_error( "ALPN", err );
    return STATUS_SUCCESS;
}

static NTSTATUS schan_get_application_protocol( void *args )
{
    const struct get_application_protocol_params *params = args;
    struct pw_session *session = session_from_handle( params->session );
    SecPkgContext_ApplicationProtocol *protocol = params->protocol;
    const char *selected = mbedtls_ssl_get_alpn_protocol( &session->ssl );
    size_t size = selected ? strlen( selected ) : 0;

    memset( protocol, 0, sizeof(*protocol) );
    if (size && size <= sizeof(protocol->ProtocolId))
    {
        protocol->ProtoNegoStatus = SecApplicationProtocolNegotiationStatus_Success;
        protocol->ProtoNegoExt = SecApplicationProtocolNegotiationExt_ALPN;
        protocol->ProtocolIdSize = size;
        memcpy( protocol->ProtocolId, selected, size );
    }
    return SEC_E_OK;
}

static NTSTATUS schan_set_dtls_mtu( void *args )
{
    return SEC_E_OK;  /* no DTLS sessions (schan_create_session) */
}

static NTSTATUS schan_set_dtls_timeouts( void *args )
{
    return SEC_E_OK;
}

static NTSTATUS schan_allocate_certificate_credentials( void *args )
{
    const struct allocate_certificate_credentials_params *params = args;

    /* Client certificates are not used (no server sessions, no client authentication): the handle is a marker */
    if (params->cert_blob) FIXME( "PWTLS client certificate ignored (%u bytes)\n", (unsigned)params->cert_size );
    params->c->credentials = 1;
    return STATUS_SUCCESS;
}

static NTSTATUS schan_free_certificate_credentials( void *args )
{
    return STATUS_SUCCESS;
}

static NTSTATUS process_attach( void *args )
{
    static const char personal[] = "orbisdesk-schannel";
    psa_status_t psa;
    int err;

    if ((psa = psa_crypto_init()) != PSA_SUCCESS)
    {
        ERR( "PWTLS psa_crypto_init: %d\n", (int)psa );
        return STATUS_DLL_NOT_FOUND;
    }
    mbedtls_entropy_init( &entropy );
    mbedtls_ctr_drbg_init( &drbg );
    if ((err = mbedtls_ctr_drbg_seed( &drbg, mbedtls_entropy_func, &entropy,
                                      (const unsigned char *)personal, sizeof(personal) - 1 )))
    {
        log_error( "DRBG seed", err );
        mbedtls_ctr_drbg_free( &drbg );
        mbedtls_entropy_free( &entropy );
        return STATUS_DLL_NOT_FOUND;
    }
    ready = TRUE;
    ERR( "PWTLS schannel on Mbed TLS %s: TLS 1.2 and 1.3, client\n", MBEDTLS_VERSION_STRING );
    return STATUS_SUCCESS;
}

static NTSTATUS process_detach( void *args )
{
    if (ready)
    {
        mbedtls_ctr_drbg_free( &drbg );
        mbedtls_entropy_free( &entropy );
        ready = FALSE;
    }
    return STATUS_SUCCESS;
}

const unixlib_entry_t __wine_unix_call_funcs[] =
{
    process_attach,
    process_detach,
    schan_allocate_certificate_credentials,
    schan_create_session,
    schan_dispose_session,
    schan_free_certificate_credentials,
    schan_get_application_protocol,
    schan_get_cipher_info,
    schan_get_connection_info,
    schan_get_enabled_protocols,
    schan_get_key_signature_algorithm,
    schan_get_max_message_size,
    schan_get_session_cipher_block_size,
    schan_get_session_peer_certificate,
    schan_get_unique_channel_binding,
    schan_handshake,
    schan_recv,
    schan_send,
    schan_set_application_protocols,
    schan_set_dtls_mtu,
    schan_set_session_target,
    schan_set_dtls_timeouts,
};

C_ASSERT(ARRAYSIZE(__wine_unix_call_funcs) == unix_funcs_count);

/* Wine's WoW64 thunks (schannel_gnutls.c, #ifdef _WIN64 ... #endif) follow here, appended at build time. */
