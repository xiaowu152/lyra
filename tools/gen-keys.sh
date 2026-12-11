#!/bin/bash
# SPDX-License-Identifier: MIT
# Create the Lyra Secure Boot key and certificate.
#
# keys/lyra.key is the private key and never goes into git.  keys/lyra.crt
# (PEM) and keys/lyra.cer (DER) are the public half: the ISO ships the DER,
# and the same file is what the user enrols into the firmware db or MOK.
#
# Usage:  tools/gen-keys.sh
set -e
cd "$(dirname "$0")/.."
mkdir -p keys
[ -f keys/lyra.key ] && { echo "keys/lyra.key already exists - not overwriting"; exit 1; }

openssl req -new -x509 -newkey rsa:4096 \
    -keyout keys/lyra.key -out keys/lyra.crt -days 3650 -nodes \
    -subj "/C=CN/O=Lyra/CN=Lyra Secure Boot Signing" \
    -addext "basicConstraints=critical,CA:TRUE" \
    -addext "keyUsage=critical,digitalSignature,cRLSign,keyCertSign" \
    -addext "subjectKeyIdentifier=hash" 2>/dev/null
openssl x509 -in keys/lyra.crt -outform DER -out keys/lyra.cer

chmod 600 keys/lyra.key
echo "key    : keys/lyra.key (private, git-ignored)"
echo "cert   : keys/lyra.crt (PEM), keys/lyra.cer (DER)"
openssl x509 -in keys/lyra.crt -noout -subject -fingerprint -sha256
