/* SPDX-License-Identifier: LGPL-2.1-or-later */
/* Local TLS peers exercising the actual backend and Wine's complete-record input contract. */
#include "../platform/ps4/pw_schannel_mbedtls.c"
#include <mbedtls/pk.h>

int __cdecl __wine_dbg_output( const char *text ) { return fputs( text, stderr ); }
int __cdecl __wine_dbg_header( enum __wine_debug_class cls, struct __wine_debug_channel *channel,
                              const char *function ) { return 0; }

#define CHECK(c) do { if (!(c)) { fprintf(stderr, "failed line %d: %s\n", __LINE__, #c); abort(); } } while (0)
struct queue { unsigned char data[131072]; size_t size; };
struct peer { struct queue *in, *out; };

static void append( struct queue *queue, const void *data, size_t size )
{
    CHECK(queue->size + size <= sizeof(queue->data));
    memcpy(queue->data + queue->size, data, size);
    queue->size += size;
}

static void consume( struct queue *queue, size_t size )
{
    CHECK(size <= queue->size);
    queue->size -= size;
    memmove(queue->data, queue->data + size, queue->size);
}

static int peer_send( void *ctx, const unsigned char *data, size_t size )
{
    struct peer *peer = ctx;
    append(peer->out, data, size);
    return size;
}

static int peer_recv( void *ctx, unsigned char *data, size_t size )
{
    struct peer *peer = ctx;
    if (!peer->in->size) return MBEDTLS_ERR_SSL_WANT_READ;
    if (size > peer->in->size) size = peer->in->size;
    memcpy(data, peer->in->data, size);
    consume(peer->in, size);
    return size;
}

static size_t complete_record( struct queue *queue )
{
    size_t size;
    if (queue->size < 5) return 0;
    size = 5 + ((size_t)queue->data[3] << 8) + queue->data[4];
    return size <= queue->size ? size : 0;
}

static void unbound( struct pw_session *session )
{
    CHECK(!session->in.desc && !session->out.desc);
}

static NTSTATUS client_handshake( schan_session handle, struct queue *input, struct queue *output )
{
    unsigned char data[32768];
    SecBuffer in = { complete_record(input), SECBUFFER_TOKEN, input->data };
    SecBuffer out = { sizeof(data), SECBUFFER_TOKEN, data };
    SecBufferDesc input_desc = { 0, 1, &in };
    /* Freed before the next operation, just as Wine's temporary descriptor expires. */
    SecBufferDesc *output_desc = malloc(sizeof(*output_desc));
    unsigned int input_offset = 0, output_offset = 0;
    int output_idx = -1;
    struct handshake_params params = {0};
    NTSTATUS status;
    *output_desc = (SecBufferDesc){ 0, 1, &out };
    params.session = handle;
    params.input = &input_desc;
    params.input_size = in.cbBuffer;
    params.output = output_desc;
    params.input_offset = &input_offset;
    params.output_buffer_idx = &output_idx;
    params.output_offset = &output_offset;
    status = schan_handshake(&params);
    consume(input, input_offset);
    if (output_idx >= 0) append(output, data, output_offset);
    free(output_desc);
    unbound(session_from_handle(handle));
    return status;
}

static NTSTATUS client_send( schan_session handle, struct queue *output, const char *message,
                             size_t capacity )
{
    unsigned char data[4096];
    SecBuffer buffer = { capacity, SECBUFFER_TOKEN, data };
    SecBufferDesc *desc = malloc(sizeof(*desc));
    unsigned int offset = 0;
    int idx = -1;
    struct send_params params = { handle, desc, (void *)message, strlen(message), &idx, &offset };
    NTSTATUS status;
    *desc = (SecBufferDesc){ 0, 1, &buffer };
    status = schan_send(&params);
    if (status == SEC_E_OK) append(output, data, offset);
    free(desc);
    unbound(session_from_handle(handle));
    return status;
}

static NTSTATUS client_recv( schan_session handle, struct queue *input, char *message, unsigned int *length )
{
    unsigned int record = complete_record(input);
    SecBuffer buffer = { record, SECBUFFER_DATA, input->data };
    SecBufferDesc desc = { 0, 1, &buffer };
    struct recv_params params = { handle, &desc, record, message, length };
    NTSTATUS status = schan_recv(&params);
    consume(input, record);
    unbound(session_from_handle(handle));
    return status;
}

static void run( const char *cert_file, const char *key_file, BOOL tls13 )
{
    mbedtls_ssl_context server;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt cert;
    mbedtls_pk_context key;
    struct queue *to_client = calloc(1, sizeof(*to_client)), *to_server = calloc(1, sizeof(*to_server));
    struct peer transport = { to_server, to_client };
    schan_credentials credentials = { SECPKG_CRED_OUTBOUND, tls13 ? SP_PROT_TLS1_3_CLIENT : SP_PROT_TLS1_2_CLIENT, 1 };
    schan_session client;
    struct create_session_params create = { &credentials, &client };
    struct session_params dispose;
    int version = tls13 ? MBEDTLS_SSL_VERSION_TLS1_3 : MBEDTLS_SSL_VERSION_TLS1_2;
    int ret, i;
    NTSTATUS status = SEC_I_CONTINUE_NEEDED;
    char message[1024];
    unsigned int length;

    mbedtls_ssl_init(&server);
    mbedtls_ssl_config_init(&conf);
    mbedtls_x509_crt_init(&cert);
    mbedtls_pk_init(&key);
    CHECK(!mbedtls_x509_crt_parse_file(&cert, cert_file));
    CHECK(!mbedtls_pk_parse_keyfile(&key, key_file, NULL, mbedtls_ctr_drbg_random, &drbg));
    CHECK(!mbedtls_ssl_config_defaults(&conf, MBEDTLS_SSL_IS_SERVER, MBEDTLS_SSL_TRANSPORT_STREAM,
                                      MBEDTLS_SSL_PRESET_DEFAULT));
    mbedtls_ssl_conf_rng(&conf, mbedtls_ctr_drbg_random, &drbg);
    mbedtls_ssl_conf_min_tls_version(&conf, version);
    mbedtls_ssl_conf_max_tls_version(&conf, version);
    mbedtls_ssl_conf_renegotiation(&conf, MBEDTLS_SSL_RENEGOTIATION_ENABLED);
    CHECK(!mbedtls_ssl_conf_own_cert(&conf, &cert, &key));
    CHECK(!mbedtls_ssl_setup(&server, &conf));
    mbedtls_ssl_set_bio(&server, &transport, peer_send, peer_recv, NULL);
    CHECK(!schan_create_session(&create));

    for (i = 0; i < 1000; i++)
    {
        if (status != SEC_E_OK) status = client_handshake(client, to_client, to_server);
        CHECK(status == SEC_E_OK || status == SEC_I_CONTINUE_NEEDED);
        ret = mbedtls_ssl_handshake(&server);
        CHECK(!ret || ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE);
        if (!ret && status == SEC_E_OK) break;
    }
    CHECK(i < 1000);
    CHECK(client_send(client, to_server, "request", 4096) == SEC_E_OK);
    ret = mbedtls_ssl_read(&server, (unsigned char *)message, sizeof(message));
    CHECK(ret == 7 && !memcmp(message, "request", 7));
    CHECK(mbedtls_ssl_write(&server, (const unsigned char *)"response", 8) == 8);
    for (i = 0; i < 100; i++)
    {
        length = sizeof(message);
        CHECK(client_recv(client, to_client, message, &length) == SEC_E_OK);
        if (length) break; /* TLS 1.3 tickets precede application data. */
    }
    CHECK(i < 100 && length == 8 && !memcmp(message, "response", 8));

    if (!tls13)
    {
        /* A legitimate TLS 1.2 HelloRequest makes ssl_read send no_renegotiation.
         * DecryptMessage has no outgoing token: it must fail without using an old
         * handshake/send descriptor. Run under ASan to catch the original UAF. */
        CHECK(!mbedtls_ssl_renegotiate(&server));
        CHECK(complete_record(to_client));
        length = sizeof(message);
        CHECK(client_recv(client, to_client, message, &length) == SEC_E_UNSUPPORTED_FUNCTION);
        CHECK(!length);
    }
    else
    {
        /* A short output buffer exercises the send continuation cleanup. */
        CHECK(client_send(client, to_server, "short output", 1) == SEC_I_CONTINUE_NEEDED);
    }
    dispose.session = client;
    CHECK(!schan_dispose_session(&dispose));
    mbedtls_ssl_free(&server);
    mbedtls_ssl_config_free(&conf);
    mbedtls_x509_crt_free(&cert);
    mbedtls_pk_free(&key);
    free(to_client);
    free(to_server);
    printf("TLS 1.%d: handshake, request/response, descriptor lifetime and cleanup PASS\n", tls13 ? 3 : 2);
}

int main( int argc, char **argv )
{
    CHECK(argc == 3);
    CHECK(!process_attach(NULL));
    run(argv[1], argv[2], FALSE);
    run(argv[1], argv[2], TRUE);
    CHECK(!process_detach(NULL));
    return 0;
}
