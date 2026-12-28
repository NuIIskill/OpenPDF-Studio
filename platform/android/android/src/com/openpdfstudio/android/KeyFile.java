package com.openpdfstudio.android;

import java.io.ByteArrayInputStream;
import java.math.BigInteger;
import java.security.GeneralSecurityException;
import java.security.KeyFactory;
import java.security.KeyStore;
import java.security.PrivateKey;
import java.security.Signature;
import java.security.UnrecoverableKeyException;
import java.security.cert.CertificateFactory;
import java.security.cert.X509Certificate;
import java.security.spec.PKCS8EncodedKeySpec;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

import javax.crypto.Cipher;
import javax.crypto.SecretKeyFactory;
import javax.crypto.spec.IvParameterSpec;
import javax.crypto.spec.PBEKeySpec;
import javax.crypto.spec.SecretKeySpec;

/** Reads .p12 files encrypted with PBES2, which Android's own reader learned only after Android 12. */
final class KeyFile {
    private static final String DATA = "2a864886f70d010701", ENCRYPTED = "2a864886f70d010706";
    private static final String BAG = "2a864886f70d010c0a01", PBES2 = "2a864886f70d01050d";
    private static final String PRF = "2a864886f70d02", AES = "6086480165030401", DES3 = "2a864886f70d0307";
    private static final String[] HASHES = { "SHA1", "SHA224", "SHA256", "SHA384", "SHA512" };

    private final char[] word;
    private final List<X509Certificate> certificates = new ArrayList<>();
    private byte[] key;
    /** Decrypted, and what came out has not been understood yet. */
    private boolean guessed;

    // Android derives no key from an empty password. A single zero gives the same key.
    private KeyFile(char[] word) { this.word = word.length > 0 ? word : new char[1]; }

    /** Null without a key in it. A wrong password is an UnrecoverableKeyException. */
    static KeyStore.PrivateKeyEntry read(byte[] file, char[] word) throws GeneralSecurityException {
        KeyFile reader = new KeyFile(word);
        try {
            return reader.read(file);
        } catch (GeneralSecurityException e) {
            if (reader.guessed) throw new UnrecoverableKeyException("password");
            throw e;
        }
    }

    private KeyStore.PrivateKeyEntry read(byte[] file) throws GeneralSecurityException {
        Der content = new Der(file).enter().skip().enter().skip().enter();
        for (Der part = new Der(content.value()).enter(); part.more(); part.skip()) {
            Der info = part.enter();
            String kind = info.oid();
            if (kind.equals(DATA)) bags(info.enter().value());
            else if (kind.equals(ENCRYPTED)) bags(decrypt(info.enter().enter().skip().enter().skip()));
            guessed = false;
        }
        return entry();
    }

    private void bags(byte[] safe) throws GeneralSecurityException {
        for (Der list = new Der(safe).enter(); list.more(); list.skip()) {
            Der bag = list.enter();
            String kind = bag.oid();
            Der value = bag.enter();
            if (kind.equals(BAG + "01")) key = value.whole();
            else if (kind.equals(BAG + "02")) key = decrypt(value.enter());
            else if (kind.equals(BAG + "03"))
                certificates.add((X509Certificate) CertificateFactory.getInstance("X.509")
                        .generateCertificate(new ByteArrayInputStream(value.enter().skip().enter().value())));
        }
    }

    /** What follows the algorithm it was encrypted with. */
    private byte[] decrypt(Der at) throws GeneralSecurityException {
        Der algorithm = at.enter();
        if (!algorithm.oid().equals(PBES2)) throw new GeneralSecurityException("not PBES2");
        Der parts = algorithm.enter();
        Der derive = parts.enter().skip().enter();
        byte[] salt = derive.value();
        BigInteger rounds = new BigInteger(derive.skip().value());
        if (rounds.signum() <= 0 || rounds.bitLength() > 24) throw new GeneralSecurityException("rounds " + rounds);
        derive.skip();
        if (derive.more() && derive.tag() == 0x02) derive.skip();
        String hash = HASHES[0];
        if (derive.more()) {
            String prf = derive.enter().oid();
            int which = prf.startsWith(PRF) ? Integer.parseInt(prf.substring(PRF.length()), 16) - 7 : -1;
            if (which < 0 || which >= HASHES.length) throw new GeneralSecurityException("PRF " + prf);
            hash = HASHES[which];
        }
        Der scheme = parts.skip().enter();
        String cipher = scheme.oid();
        int bits = cipher.equals(DES3) ? 192 : cipher.equals(AES + "02") ? 128
                 : cipher.equals(AES + "16") ? 192 : cipher.equals(AES + "2a") ? 256 : 0;
        if (bits == 0) throw new GeneralSecurityException("cipher " + cipher);
        String name = cipher.equals(DES3) ? "DESede" : "AES";
        byte[] secret = SecretKeyFactory.getInstance("PBKDF2WithHmac" + hash)
                .generateSecret(new PBEKeySpec(word, salt, rounds.intValue(), bits)).getEncoded();
        Cipher plain = Cipher.getInstance(name + "/CBC/PKCS5Padding");
        plain.init(Cipher.DECRYPT_MODE, new SecretKeySpec(secret, name), new IvParameterSpec(scheme.value()));
        byte[] hidden = at.skip().value();
        guessed = true;
        return plain.doFinal(hidden);
    }

    private KeyStore.PrivateKeyEntry entry() throws GeneralSecurityException {
        if (key == null) return null;
        for (String kind : new String[] { "RSA", "EC" }) {
            PrivateKey made;
            try {
                made = KeyFactory.getInstance(kind).generatePrivate(new PKCS8EncodedKeySpec(key));
            } catch (GeneralSecurityException e) {
                continue;
            }
            for (X509Certificate own : certificates)
                if (belongs(made, own)) return new KeyStore.PrivateKeyEntry(made, chain(own));
        }
        return null;
    }

    private static boolean belongs(PrivateKey key, X509Certificate certificate) throws GeneralSecurityException {
        if (!key.getAlgorithm().equals(certificate.getPublicKey().getAlgorithm())) return false;
        String how = key.getAlgorithm().equals("EC") ? "SHA256withECDSA" : "SHA256withRSA";
        Signature signature = Signature.getInstance(how);
        signature.initSign(key);
        signature.update(certificate.getEncoded());
        byte[] signed = signature.sign();
        signature = Signature.getInstance(how);
        signature.initVerify(certificate.getPublicKey());
        signature.update(certificate.getEncoded());
        try {
            return signature.verify(signed);
        } catch (GeneralSecurityException e) {
            return false;
        }
    }

    private X509Certificate[] chain(X509Certificate last) {
        List<X509Certificate> chain = new ArrayList<>();
        for (X509Certificate next = last; next != null && !chain.contains(next); ) {
            chain.add(next);
            X509Certificate issuer = null;
            for (X509Certificate other : certificates)
                if (other.getSubjectX500Principal().equals(next.getIssuerX500Principal())) issuer = other;
            next = issuer;
        }
        return chain.toArray(new X509Certificate[0]);
    }

    /** One element after the other of a DER sequence. */
    private static final class Der {
        private final byte[] data;
        private int at, end;

        Der(byte[] data) { this(data, 0, data.length); }
        private Der(byte[] data, int at, int end) { this.data = data; this.at = at; this.end = end; }

        boolean more() { return at < end; }
        int tag() { return data[at] & 0xff; }

        /** The start and end of what the element holds. */
        private int[] range() throws GeneralSecurityException {
            int from = at + 2;
            if (from > end) throw new GeneralSecurityException("DER ends");
            int length = data[at + 1] & 0xff;
            if (length >= 0x80) {
                int bytes = length & 0x7f;
                if (bytes == 0 || bytes > 3 || from + bytes > end) throw new GeneralSecurityException("DER length");
                length = 0;
                while (bytes-- > 0) length = length << 8 | data[from++] & 0xff;
            }
            if (length > end - from) throw new GeneralSecurityException("DER length");
            return new int[] { from, from + length };
        }

        Der enter() throws GeneralSecurityException {
            int[] range = range();
            return new Der(data, range[0], range[1]);
        }

        Der skip() throws GeneralSecurityException {
            at = range()[1];
            return this;
        }

        byte[] value() throws GeneralSecurityException {
            int[] range = range();
            return Arrays.copyOfRange(data, range[0], range[1]);
        }

        byte[] whole() throws GeneralSecurityException {
            return Arrays.copyOfRange(data, at, range()[1]);
        }

        /** The object identifier here in hexadecimal digits, and past it. */
        String oid() throws GeneralSecurityException {
            StringBuilder text = new StringBuilder();
            for (byte b : value()) text.append(String.format("%02x", b));
            skip();
            return text.toString();
        }
    }
}
