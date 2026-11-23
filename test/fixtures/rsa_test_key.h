// THROWAWAY 1024-bit RSA key pair generated for the RSA interoperability round-trip test only
// (PLAN.md §5.2). It protects nothing and is used nowhere else. tools/rsa_roundtrip.py uses the
// same private key to decrypt device output on the host as a second, independent implementation.
#pragma once
static const char kTestRsaPublicPem[] =
    "-----BEGIN PUBLIC KEY-----\n"
    "MIGfMA0GCSqGSIb3DQEBAQUAA4GNADCBiQKBgQDYCxLJ0ym4stmn3sFIXkE6OVqG\n"
    "AyCPw3GRmaUDN5M+RN5fxv/pQGJpDkm08rLW9TmxmBznIR9qZiyR02usD2xMpGmE\n"
    "JewgLGZ/vjVy6mDi5vBh5gmOpCJ5roOPliLAog43OtKaymDg/ybsqNd8hoLY4wbZ\n"
    "m9pzPrH0OmArN518NwIDAQAB\n"
    "-----END PUBLIC KEY-----\n";
static const char kTestRsaPrivatePem[] =
    "-----BEGIN RSA PRIVATE KEY-----\n"
    "MIICXgIBAAKBgQDYCxLJ0ym4stmn3sFIXkE6OVqGAyCPw3GRmaUDN5M+RN5fxv/p\n"
    "QGJpDkm08rLW9TmxmBznIR9qZiyR02usD2xMpGmEJewgLGZ/vjVy6mDi5vBh5gmO\n"
    "pCJ5roOPliLAog43OtKaymDg/ybsqNd8hoLY4wbZm9pzPrH0OmArN518NwIDAQAB\n"
    "AoGBAKigVATl5e2843hMvM5Qi1b3xzlMnZC4ux8rLooJSctTk8JsH/kegPGA7nTm\n"
    "7kIr2+FLWlvpFY1FvMoBnEwLKbplgPQEGi7fvbQyBtHzJp1cR9gVPpvE4CdHAWu+\n"
    "gsQOp4sOFP7T3pHnm47ySxrSEGohAD97ePMs7KqWRwjY7hLJAkEA7bdMVKIUSgwY\n"
    "j7dV4Nlt7I2GKTH3nJt8aDSsyry6v2Nx1a9EJGBSE3w6e5cbQ9aXDmKa3IMBauIb\n"
    "HTVpQYAH9QJBAOipCDGL7pkCBvmCSEl9cfiIj6cCNsnkH8P4UpzNnsiewvHXihJC\n"
    "cyyZXMEMAZtWjXFmCmQJHU94oWcv1jH0k/sCQGXoAVn6zZXcz560qqUksOIK3avF\n"
    "VvAVG+UUR8r101z+xaskYqLxg94EkJGw+qg/UyyAiwDjTHVEjvkbj47b0w0CQQDe\n"
    "C6yRNN6TUvb7HBcHZFzoeNS47IkDp9+VNaMKmcdn6vVcwHu6r4aiUv/OEjpaWYGG\n"
    "b3+NN5GsrhFEnMgNR0IPAkEA2S/viZSfK2gTqgm3mYrpdzcPwkuCj2kDHGvydyzZ\n"
    "DrkiSUNmpuHAfO9aHZ+W4etr6WJiSYr3yKI7leBtRxXbhw==\n"
    "-----END RSA PRIVATE KEY-----\n";
