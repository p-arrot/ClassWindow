#include "runtime.hpp"
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/x509v3.h>
#include <fstream>
#include <memory>
#include <stdexcept>

namespace cw {
namespace {
using Cert = std::unique_ptr<X509,decltype(&X509_free)>;
using Key = std::unique_ptr<EVP_PKEY,decltype(&EVP_PKEY_free)>;
using Bio = std::unique_ptr<BIO,decltype(&BIO_free)>;

void check(bool ok) { if (!ok) throw std::runtime_error("TLS certificate creation failed"); }
Key makekey() {
    Key result(EVP_PKEY_Q_keygen(nullptr, nullptr, "EC", "prime256v1"), EVP_PKEY_free);
    check(bool(result));
    return result;
}
Cert makecert(const std::string& commonName, EVP_PKEY* key, X509* ca,
              EVP_PKEY* issuerKey, const std::string& ip) {
    Cert cert(X509_new(), X509_free);
    check(cert && X509_set_version(cert.get(), 2));
    unsigned char serial[16];
    check(RAND_bytes(serial,sizeof serial)==1);
    std::unique_ptr<BIGNUM,decltype(&BN_free)> bn(BN_bin2bn(serial,sizeof serial,nullptr),BN_free);
    check(bn && BN_to_ASN1_INTEGER(bn.get(),X509_get_serialNumber(cert.get())));
    check(X509_gmtime_adj(X509_getm_notBefore(cert.get()),-600));
    check(X509_gmtime_adj(X509_getm_notAfter(cert.get()),(ca ? 365L : 3650L)*86400));
    check(X509_set_pubkey(cert.get(),key));
    auto name = X509_get_subject_name(cert.get());
    check(name && X509_NAME_add_entry_by_txt(name,"CN",MBSTRING_ASC,
          reinterpret_cast<const unsigned char*>(commonName.c_str()),-1,-1,0));
    check(X509_set_issuer_name(cert.get(),ca ? X509_get_subject_name(ca) : name));
    X509V3_CTX ctx{};
    X509V3_set_ctx(&ctx, ca ? ca : cert.get(), cert.get(), nullptr, nullptr, 0);
    auto ext=[&](int id,std::string value) {
        std::unique_ptr<X509_EXTENSION,decltype(&X509_EXTENSION_free)> e(
            X509V3_EXT_conf_nid(nullptr,&ctx,id,value.data()),X509_EXTENSION_free);
        check(e && X509_add_ext(cert.get(),e.get(),-1));
    };
    ext(NID_basic_constraints,ca ? "critical,CA:FALSE" : "critical,CA:TRUE,pathlen:0");
    ext(NID_key_usage,ca ? "critical,digitalSignature" : "critical,keyCertSign,cRLSign");
    ext(NID_subject_key_identifier,"hash");
    if (ca) {
        ext(NID_authority_key_identifier,"keyid:always");
        ext(NID_ext_key_usage,"serverAuth");
        ext(NID_subject_alt_name,"IP:"+ip);
    }
    check(X509_sign(cert.get(),issuerKey,EVP_sha256()) > 0);
    return cert;
}
void writePem(const std::filesystem::path& path, X509* cert, EVP_PKEY* key=nullptr) {
    Bio bio(BIO_new(BIO_s_mem()),BIO_free);
    check(bio && PEM_write_bio_X509(bio.get(),cert));
    if (key) check(PEM_write_bio_PrivateKey(bio.get(),key,nullptr,nullptr,0,nullptr,nullptr));
    char* data = nullptr;
    auto size=BIO_get_mem_data(bio.get(),&data);
    std::ofstream file(path,std::ios::binary);
    file.exceptions(std::ios::failbit|std::ios::badbit);
    file.write(data,size);
    file.close();
}
}

std::string issue_certificate(const std::filesystem::path& dir,const std::string& ip) {
    // One ephemeral signing key per installation. Only the server leaf key is persisted.
    auto signing=makekey(), key=makekey();
    auto ca=makecert("ClassWindow LAN "+ip, signing.get(), nullptr, signing.get(), ip);
    auto leaf=makecert(ip,key.get(),ca.get(),signing.get(),ip);
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int size=0;
    check(X509_digest(ca.get(),EVP_sha256(),digest,&size));
    std::string fp;
    const char hex[]="0123456789ABCDEF";
    for(unsigned i=0;i<size;++i) { fp+=hex[digest[i]>>4]; fp+=hex[digest[i]&15]; }
    writePem(dir/"server.pem",leaf.get(),key.get());
    writePem(dir/"ClassWindow-CA.cer",ca.get());
    return fp;
}
}
