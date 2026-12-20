"""Create a firmware header with the server key and one pinned client key."""

import argparse
import os
from pathlib import Path
import subprocess


def openssl(command, source, *options):
    return subprocess.check_output(["openssl", command, "-in", source, *options])


def c_array(name, data):
    lines = [
        "    " + ", ".join(f"0x{byte:02x}" for byte in data[start : start + 12]) + ","
        for start in range(0, len(data), 12)
    ]
    return f"static const unsigned char {name}[] = {{\n" + "\n".join(lines) + "\n};\n"


def der_element(data, offset, tag):
    if offset >= len(data) or data[offset] != tag:
        raise ValueError("unexpected certificate DER element")
    length_byte = data[offset + 1]
    if length_byte < 128:
        length, header = length_byte, 2
    else:
        count = length_byte & 0x7F
        if count == 0 or count > 4 or offset + 2 + count > len(data):
            raise ValueError("invalid certificate DER length")
        length = int.from_bytes(data[offset + 2 : offset + 2 + count], "big")
        header = 2 + count
    end = offset + header + length
    if end > len(data):
        raise ValueError("truncated certificate DER element")
    return data[offset + header : end], end


def client_identity(certificate):
    outer, end = der_element(certificate, 0, 0x30)
    if end != len(certificate):
        raise ValueError("trailing certificate DER data")
    tbs, _ = der_element(outer, 0, 0x30)
    offset = 0
    if tbs[0] == 0xA0:
        _, offset = der_element(tbs, offset, 0xA0)
    for tag in (0x02, 0x30, 0x30, 0x30):
        _, offset = der_element(tbs, offset, tag)
    subject_start = offset
    _, offset = der_element(tbs, offset, 0x30)
    subject = tbs[subject_start:offset]
    spki, _ = der_element(tbs, offset, 0x30)
    algorithm, offset = der_element(spki, 0, 0x30)
    key, key_end = der_element(spki, offset, 0x03)
    ec_public_key_oid = bytes.fromhex("06072a8648ce3d0201")
    p256_oid = bytes.fromhex("06082a8648ce3d030107")
    if algorithm != ec_public_key_oid + p256_oid or key_end != len(spki):
        raise ValueError("client certificate must use an EC P-256 key")
    if len(key) != 66 or key[:2] != b"\x00\x04":
        raise ValueError("client certificate needs an uncompressed P-256 key")
    return subject, key[1:]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("certificate", help="PEM server certificate")
    parser.add_argument("private_key", help="PEM P-256 private key")
    parser.add_argument("client_certificate", help="PEM client certificate")
    parser.add_argument("client_private_key", help="PEM P-256 client key")
    parser.add_argument("output", type=Path, help="Path to a new C header")
    args = parser.parse_args()

    certificate_public_key = openssl("x509", args.certificate, "-pubkey", "-noout")
    private_public_key = openssl("pkey", args.private_key, "-pubout")
    if certificate_public_key != private_public_key:
        parser.error("the certificate and private key do not match")
    client_public_key = openssl("x509", args.client_certificate, "-pubkey", "-noout")
    client_private_public_key = openssl("pkey", args.client_private_key, "-pubout")
    if client_public_key != client_private_public_key:
        parser.error("the client certificate and private key do not match")

    certificate = openssl("x509", args.certificate, "-outform", "DER")
    client_certificate = openssl("x509", args.client_certificate, "-outform", "DER")
    try:
        client_name, client_key = client_identity(client_certificate)
    except (IndexError, ValueError) as exc:
        parser.error(str(exc))
    private_key = openssl("pkey", args.private_key, "-outform", "DER")
    descriptor = os.open(args.output, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(descriptor, "w") as out:
        out.write("#pragma once\n\n")
        out.write(c_array("cdsTlsCertificate", certificate))
        out.write(c_array("cdsTlsPrivateKey", private_key))
        out.write(c_array("cdsClientCertificateName", client_name))
        out.write(c_array("cdsClientPublicKey", client_key))


if __name__ == "__main__":
    main()
