#include "DraftRuleFeed.h"
#include "DraftRules.h"
#ifdef Q_OS_MACOS
#include <Security/Security.h>
#elif defined(Q_OS_WIN)
#include <windows.h>
#include <wincrypt.h>
#include <algorithm>
#else
#include <openssl/evp.h>
#endif

// RSA PKCS#1 v1.5 with SHA-256. Only the public key ships in the application.
bool DraftRuleFeed::verify(const QByteArray &payload,const QByteArray &signature) {
    const auto key=QByteArray::fromBase64(draftKey);
    if (payload.isEmpty() || payload.size()>maxBytes || signature.size()!=384) return false;
#ifdef Q_OS_MACOS
    auto data=[](const QByteArray &bytes) {
        return CFDataCreate(nullptr,reinterpret_cast<const UInt8 *>(bytes.constData()),bytes.size());
    };
    auto der=data(key), body=data(payload), sig=data(signature);
    const void *keys[]={kSecAttrKeyType,kSecAttrKeyClass};
    const void *values[]={kSecAttrKeyTypeRSA,kSecAttrKeyClassPublic};
    auto attrs=CFDictionaryCreate(nullptr,keys,values,2,nullptr,nullptr);
    auto pub=SecKeyCreateWithData(der,attrs,nullptr);
    bool ok=pub && SecKeyVerifySignature(pub,kSecKeyAlgorithmRSASignatureMessagePKCS1v15SHA256,body,sig,nullptr);
    if (pub) CFRelease(pub);
    CFRelease(attrs); CFRelease(der); CFRelease(body); CFRelease(sig);
    return ok;
#elif defined(Q_OS_WIN)
    HCRYPTPROV provider=0;
    HCRYPTKEY pub=0;
    HCRYPTHASH hash=0;
    BYTE *blob=nullptr;
    DWORD size=0;
    auto reversed=signature;
    std::reverse(reversed.begin(),reversed.end());
    auto ptr=[](const QByteArray &b){return reinterpret_cast<const BYTE *>(b.constData());};
    bool ok=CryptAcquireContextW(&provider,nullptr,nullptr,PROV_RSA_AES,CRYPT_VERIFYCONTEXT) &&
        CryptDecodeObjectEx(X509_ASN_ENCODING,RSA_CSP_PUBLICKEYBLOB,ptr(key),DWORD(key.size()),
                            CRYPT_DECODE_ALLOC_FLAG,nullptr,&blob,&size) &&
        CryptImportKey(provider,blob,size,0,0,&pub) &&
        CryptCreateHash(provider,CALG_SHA_256,0,0,&hash) &&
        CryptHashData(hash,ptr(payload),DWORD(payload.size()),0) &&
        CryptVerifySignatureW(hash,ptr(reversed),DWORD(reversed.size()),pub,nullptr,0);
    if (hash) CryptDestroyHash(hash);
    if (pub) CryptDestroyKey(pub);
    if (provider) CryptReleaseContext(provider,0);
    if (blob) LocalFree(blob);
    return ok;
#else
    auto p=reinterpret_cast<const unsigned char *>(key.constData());
    auto pub=d2i_PublicKey(EVP_PKEY_RSA,nullptr,&p,key.size());
    auto ctx=EVP_MD_CTX_new();
    bool ok=pub && ctx && EVP_DigestVerifyInit(ctx,nullptr,EVP_sha256(),nullptr,pub)==1 &&
        EVP_DigestVerify(ctx,reinterpret_cast<const unsigned char *>(signature.constData()),signature.size(),
                         reinterpret_cast<const unsigned char *>(payload.constData()),payload.size())==1;
    EVP_MD_CTX_free(ctx);
    EVP_PKEY_free(pub);
    return ok;
#endif
}
