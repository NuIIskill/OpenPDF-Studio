package com.openpdfstudio.android;

import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.security.keystore.KeyProtection;
import android.util.Log;

import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.math.BigInteger;
import java.security.Key;
import java.security.KeyPairGenerator;
import java.security.KeyStore;
import java.security.PrivateKey;
import java.security.Signature;
import java.security.UnrecoverableKeyException;
import java.security.cert.CertPathBuilder;
import java.security.cert.CertStore;
import java.security.cert.Certificate;
import java.security.cert.CertificateFactory;
import java.security.cert.CollectionCertStoreParameters;
import java.security.cert.PKIXBuilderParameters;
import java.security.cert.X509CertSelector;
import java.security.cert.X509Certificate;
import java.security.spec.MGF1ParameterSpec;
import java.security.spec.PSSParameterSpec;
import java.security.spec.RSAKeyGenParameterSpec;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Date;
import java.util.List;
import java.util.UUID;

import javax.security.auth.x500.X500Principal;

/** The app's signing keys in Android's keystore, and Android's part in checking signatures. */
public final class Certificates {
    private static final String TAG = "OpenPDF";
    private static final String STORE = "AndroidKeyStore";
    private static final String OWN = "signer-";

    private Certificates() {}

    private static KeyStore store(String name) throws Exception {
        KeyStore store = KeyStore.getInstance(name);
        store.load(null);
        return store;
    }

    private static X509Certificate certificate(byte[] der) throws Exception {
        return (X509Certificate) CertificateFactory.getInstance("X.509")
                .generateCertificate(new ByteArrayInputStream(der));
    }

    /** The certificates with a key of the app. */
    public static String[] list() {
        List<String> own = new ArrayList<>();
        try {
            for (String alias : Collections.list(store(STORE).aliases())) if (alias.startsWith(OWN)) own.add(alias);
        } catch (Exception e) {
            Log.w(TAG, "keystore", e);
        }
        Collections.sort(own);
        return own.toArray(new String[0]);
    }

    public static byte[][] chain(String alias) {
        try {
            Certificate[] chain = store(STORE).getCertificateChain(alias);
            if (chain == null) return null;
            byte[][] out = new byte[chain.length][];
            for (int i = 0; i < chain.length; ++i) out[i] = chain[i].getEncoded();
            return out;
        } catch (Exception e) {
            Log.w(TAG, "certificate", e);
            return null;
        }
    }

    /** Makes a key that never leaves the keystore, with a self-signed certificate. */
    public static String create(byte[] subject, byte[] serial, long from, long to) {
        String alias = OWN + UUID.randomUUID();
        try {
            KeyPairGenerator generator = KeyPairGenerator.getInstance(KeyProperties.KEY_ALGORITHM_RSA, STORE);
            generator.initialize(new KeyGenParameterSpec.Builder(alias, KeyProperties.PURPOSE_SIGN)
                    .setAlgorithmParameterSpec(new RSAKeyGenParameterSpec(3072, RSAKeyGenParameterSpec.F4))
                    .setDigests(KeyProperties.DIGEST_SHA256)
                    .setSignaturePaddings(KeyProperties.SIGNATURE_PADDING_RSA_PKCS1)
                    .setCertificateSubject(new X500Principal(subject))
                    .setCertificateSerialNumber(new BigInteger(1, serial))
                    .setCertificateNotBefore(new Date(from))
                    .setCertificateNotAfter(new Date(to))
                    .build());
            generator.generateKeyPair();
            return alias;
        } catch (Exception e) {
            Log.w(TAG, "new certificate", e);
            remove(alias);
            return null;
        }
    }

    /** Takes in the key of a .p12 file: its alias, empty for a wrong password, null for no such file. */
    public static String load(byte[] file, String password) {
        String alias = take(file, password.toCharArray());
        // Android derives no key from an empty password. A single zero gives the same key.
        return password.isEmpty() && "".equals(alias) ? take(file, new char[1]) : alias;
    }

    private static String take(byte[] file, char[] word) {
        try {
            KeyStore.PrivateKeyEntry own = null;
            try {
                KeyStore source = KeyStore.getInstance("PKCS12");
                source.load(new ByteArrayInputStream(file), word);
                for (String name : Collections.list(source.aliases())) {
                    Key key = source.getKey(name, word);
                    Certificate[] chain = source.getCertificateChain(name);
                    if (own == null && key instanceof PrivateKey && chain != null && chain.length > 0)
                        own = new KeyStore.PrivateKeyEntry((PrivateKey) key, chain);
                }
            } catch (IOException e) {
                String text = String.valueOf(e.getMessage());
                if (text.contains("password") || text.contains("mac") || e.getCause() != null) return "";
                own = KeyFile.read(file, word);
            }
            if (own == null) return null;
            String alias = OWN + UUID.randomUUID();
            KeyProtection.Builder use = new KeyProtection.Builder(KeyProperties.PURPOSE_SIGN)
                    .setDigests(KeyProperties.DIGEST_SHA256);
            if (own.getPrivateKey().getAlgorithm().equals("RSA"))
                use.setSignaturePaddings(KeyProperties.SIGNATURE_PADDING_RSA_PKCS1);
            store(STORE).setEntry(alias, own, use.build());
            return alias;
        } catch (UnrecoverableKeyException e) {
            return "";
        } catch (Exception e) {
            Log.w(TAG, "certificate file", e);
            return null;
        }
    }

    public static boolean remove(String alias) {
        try {
            KeyStore store = store(STORE);
            store.deleteEntry(alias);
            return !store.containsAlias(alias);
        } catch (Exception e) {
            Log.w(TAG, "remove certificate", e);
            return false;
        }
    }

    public static byte[] sign(String alias, byte[] data) {
        try {
            PrivateKey key = (PrivateKey) store(STORE).getKey(alias, null);
            Signature signature = Signature.getInstance(
                    key.getAlgorithm().equals("EC") ? "SHA256withECDSA" : "SHA256withRSA");
            signature.initSign(key);
            signature.update(data);
            return signature.sign();
        } catch (Exception e) {
            Log.w(TAG, "sign", e);
            return null;
        }
    }

    /** Whether the certificate's key made the signature; mask is the hash of PSS padding, else empty. */
    public static boolean verify(byte[] der, String algorithm, String hash, String mask, int salt,
                                 byte[] data, byte[] value) {
        try {
            Signature signature = Signature.getInstance(algorithm);
            if (!mask.isEmpty())
                signature.setParameter(new PSSParameterSpec(hash, "MGF1", new MGF1ParameterSpec(mask), salt, 1));
            signature.initVerify(certificate(der).getPublicKey());
            signature.update(data);
            return signature.verify(value);
        } catch (Exception e) {
            Log.w(TAG, "verify", e);
            return false;
        }
    }

    /** Whether the first certificate leads to one the device trusts. */
    public static boolean trusted(byte[][] ders, long at) {
        try {
            return trusted(ders, at, store("AndroidCAStore"));
        } catch (Exception e) {
            return false;
        }
    }

    static boolean trusted(byte[][] ders, long at, KeyStore anchors) throws Exception {
        List<X509Certificate> certificates = new ArrayList<>();
        for (byte[] der : ders) certificates.add(certificate(der));
        X509Certificate signer = certificates.get(0);
        Date date = new Date(at);
        signer.checkValidity(date);
        if (anchors.getCertificateAlias(signer) != null) return true;

        X509CertSelector target = new X509CertSelector();
        target.setCertificate(signer);
        PKIXBuilderParameters parameters = new PKIXBuilderParameters(anchors, target);
        parameters.addCertStore(CertStore.getInstance("Collection", new CollectionCertStoreParameters(certificates)));
        parameters.setRevocationEnabled(false);
        parameters.setDate(date);
        CertPathBuilder.getInstance("PKIX").build(parameters);
        return true;
    }
}
