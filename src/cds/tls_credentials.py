"""Create a private firmware credentials header from an X.509 cert and EC key."""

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


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("certificate", help="PEM server certificate")
    parser.add_argument("private_key", help="PEM P-256 private key")
    parser.add_argument("output", type=Path, help="Path to a new C header")
    args = parser.parse_args()

    certificate_public_key = openssl("x509", args.certificate, "-pubkey", "-noout")
    private_public_key = openssl("pkey", args.private_key, "-pubout")
    if certificate_public_key != private_public_key:
        parser.error("the certificate and private key do not match")

    certificate = openssl("x509", args.certificate, "-outform", "DER")
    private_key = openssl("pkey", args.private_key, "-outform", "DER")
    descriptor = os.open(args.output, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    with os.fdopen(descriptor, "w") as out:
        out.write("#pragma once\n\n")
        out.write(c_array("cdsTlsCertificate", certificate))
        out.write(c_array("cdsTlsPrivateKey", private_key))


if __name__ == "__main__":
    main()
