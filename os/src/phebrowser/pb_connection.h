// Copyright The Phorepoc Authors
// SPDX-License-Identifier: EPL-2.0 OR GPL-2.0-or-later

// pb_connection.h -- the text behind the padlock: how the page came, and the certificates that prove who sent it. The engine
// hands the certificates over as they are (phewebengine.h, get_certificate); the platform's X.509 classes read them.
#ifndef PB_CONNECTION_H
#define PB_CONNECTION_H

#include <e32base.h>
#include <phorepoc/phewebengine.h>
#include <x509cert.h>
#include <x509certext.h>
#include <x509gn.h>
#include <x509keys.h>
#include <x500dn.h>
#include <x520ava.h>
#include <hash.h>

// a text that grows
class CPbText : public CBase
	{
public:
	static CPbText* NewLC()
		{
		CPbText* self = new(ELeave) CPbText;
		CleanupStack::PushL(self);
		self->iText.CreateL(2048);
		return self;
		}
	~CPbText() { iText.Close(); }
	void AddL(const TDesC& aText)
		{
		if (iText.Length() + aText.Length() > iText.MaxLength())
			iText.ReAllocL((iText.Length() + aText.Length()) * 2);
		iText.Append(aText);
		}
	void AddL(const char* aText)
		{
		const TPtrC8 text(reinterpret_cast<const TUint8*>(aText));
		HBufC* wide = HBufC::NewLC(text.Length() + 1);
		wide->Des().Copy(text);
		AddL(*wide);
		CleanupStack::PopAndDestroy(wide);
		}
	void NumL(TInt aValue) { TBuf<16> n; n.Num(aValue); AddL(n); }
	void HexL(const TDesC8& aBytes)                   // pairs of bytes: "0A1B 2C3D"
		{
		TBuf<8> part;
		for (TInt i = 0; i < aBytes.Length(); ++i)
			{
			part.Zero();
			if (i && !(i & 1))
				part.Append(' ');
			part.AppendNumFixedWidthUC(aBytes[i], EHex, 2);
			AddL(part);
			}
		}
	const TDesC& Text() const { return iText; }
private:
	RBuf iText;
	};

namespace PbConnection
	{
	// core's TAlgorithmId for elliptic-curve keys (os/toolchain/shims/x509_ec); the platform's list ends with SHA-512 = 9
	const TInt KAlgorithmEC = 10;

	inline const char* ErrorText(TInt aError)
		{
		switch (aError)
			{
		case PHE_CERT_OK: return NULL;
		case PHE_CERT_NO_ISSUER: return "Issued by an authority this device does not trust";
		case PHE_CERT_SIGNATURE: return "The signature is wrong";
		case PHE_CERT_NOT_YET_VALID: return "Not valid yet";
		case PHE_CERT_EXPIRED: return "Expired";
		case PHE_CERT_SELF_SIGNED: return "Signed by itself, by no authority this device trusts";
		case PHE_CERT_REVOKED: return "Withdrawn by its authority";
		case PHE_CERT_WRONG_HOST: return "Belongs to another address";
		default: return "Could not be verified";
			}
		}

	inline const char* AlgorithmText(TInt aId)
		{
		switch (aId)
			{
		case ERSA: return "RSA";
		case EDSA: return "DSA";
		case EDH: return "DH";
		case EMD2: return "MD2";
		case EMD5: return "MD5";
		case ESHA1: return "SHA-1";
		case ESHA224: return "SHA-224";
		case ESHA256: return "SHA-256";
		case ESHA384: return "SHA-384";
		case ESHA512: return "SHA-512";
		case KAlgorithmEC: return "EC";
		default: return "unknown";
			}
		}

	// "common name, organisation" of one side
	inline void NameL(CPbText& aOut, const CX500DistinguishedName& aName)
		{
		static const TDesC* const fields[] = { &KX520CommonName, &KX520OrganizationalUnitName, &KX520OrganizationName, &KX520CountryName };
		TBool any = EFalse;
		for (TUint i = 0; i < sizeof fields / sizeof fields[0]; ++i)
			{
			HBufC* part = aName.ExtractFieldL(*fields[i]);
			if (!part)
				continue;
			CleanupStack::PushL(part);
			if (part->Length())
				{
				if (any)
					aOut.AddL(", ");
				aOut.AddL(*part);
				any = ETrue;
				}
			CleanupStack::PopAndDestroy(part);
			}
		if (!any)
			aOut.AddL("(no name)");
		}

	inline void DateL(CPbText& aOut, const TTime& aTime)
		{
		const TDateTime d = aTime.DateTime();
		TBuf<16> text;
		text.Format(_L("%04d-%02d-%02d"), d.Year(), d.Month() + 1, d.Day() + 1);
		aOut.AddL(text);
		}

	// the addresses the certificate is good for
	inline void AddressesL(CPbText& aOut, const CX509Certificate& aCert)
		{
		const CX509CertExtension* ext = aCert.Extension(KSubjectAltName);
		if (!ext)
			return;
		CX509AltNameExt* names = CX509AltNameExt::NewLC(ext->Data());
		const CArrayPtrFlat<CX509GeneralName>& list = names->AltName();
		TInt n = 0;
		for (TInt i = 0; i < list.Count(); ++i)
			{
			if (list.At(i)->Tag() != EX509DNSName)
				continue;
			CX509DNSName* name = CX509DNSName::NewLC(list.At(i)->Data());
			aOut.AddL(n++ ? ", " : "Addresses: ");
			aOut.AddL(name->Name());
			CleanupStack::PopAndDestroy(name);
			}
		if (n)
			aOut.AddL("\n");
		CleanupStack::PopAndDestroy(names);
		}

	inline void KeyL(CPbText& aOut, const CX509Certificate& aCert)
		{
		const CSubjectPublicKeyInfo& key = aCert.PublicKey();
		aOut.AddL("Key: ");
		aOut.AddL(AlgorithmText(key.AlgorithmId()));
		TInt bits = 0;
		if (key.AlgorithmId() == ERSA)
			{
			TX509KeyFactory factory;
			CRSAPublicKey* rsa = factory.RSAPublicKeyL(key.KeyData());
			bits = rsa->N().BitCount();
			delete rsa;
			}
		else if (static_cast<TInt>(key.AlgorithmId()) == KAlgorithmEC)
			{
			bits = (key.KeyData().Length() - 1) / 2 * 8;  // an uncompressed point: 0x04, x, y
			if (bits == 528)
				bits = 521;
			}
		if (bits > 0)
			{
			aOut.AddL(", ");
			aOut.NumL(bits);
			aOut.AddL(" bits");
			}
		aOut.AddL("\nSignature: ");
		aOut.AddL(AlgorithmText(aCert.SigningAlgorithm().DigestAlgorithm().Algorithm()));
		aOut.AddL(" with ");
		aOut.AddL(AlgorithmText(aCert.SigningAlgorithm().AsymmetricAlgorithm().Algorithm()));
		aOut.AddL("\n");
		}

	inline void CertificateL(CPbText& aOut, const TDesC8& aDer, TInt aIndex)
		{
		CX509Certificate* cert = CX509Certificate::NewLC(aDer);
		aOut.AddL("Issued to: ");
		NameL(aOut, cert->SubjectName());
		aOut.AddL("\nIssued by: ");
		NameL(aOut, cert->IssuerName());
		aOut.AddL("\nValid: ");
		DateL(aOut, cert->ValidityPeriod().Start());
		aOut.AddL(" to ");
		DateL(aOut, cert->ValidityPeriod().Finish());
		aOut.AddL("\n");
		if (aIndex == 0)
			TRAP_IGNORE(AddressesL(aOut, *cert));
		KeyL(aOut, *cert);
		aOut.AddL("Serial number: ");
		aOut.HexL(cert->SerialNumber());
		CSHA2* sha = CSHA2::NewLC(E256Bit);
		aOut.AddL("\nSHA-256: ");
		aOut.HexL(sha->Final(aDer));
		aOut.AddL("\n");
		CleanupStack::PopAndDestroy(2, cert);
		}

	// False: the engine is older than this part of the interface
	inline TBool Offered(const PheWebEngineApi* aApi)
		{
		return aApi && aApi->size >= _FOFF(PheWebEngineApi, get_certificate) + sizeof(aApi->get_certificate)
				&& aApi->get_connection && aApi->get_certificate;
		}

	// What the engine knows about the page a view shows now; no level = no padlock
	inline TInt Security(const PheWebEngineApi* aApi, PheView aView)
		{
		PheConnection con;
		Mem::FillZ(&con, sizeof con);
		con.size = sizeof con;
		return Offered(aApi) && aApi->get_connection(aView, &con) == 0 ? con.security : PHE_SEC_NONE;
		}

	// The whole text for a view; on the cleanup stack
	inline CPbText* TextLC(const PheWebEngineApi* aApi, PheView aView, TInt aSecurity, const TDesC& aUrl)
		{
		CPbText* out = CPbText::NewLC();
		PheConnection con;
		Mem::FillZ(&con, sizeof con);
		con.size = sizeof con;
		if (Offered(aApi) && aApi->get_connection(aView, &con) == 0)
			aSecurity = con.security;
		else
			con.cert_count = 0;
		switch (aSecurity)
			{
		case PHE_SEC_SECURE: out->AddL("The connection is encrypted and the site's certificate is valid.\n"); break;
		case PHE_SEC_MIXED: out->AddL("The page is encrypted, but parts of it came over a connection that is not.\n"); break;
		case PHE_SEC_BROKEN: out->AddL("The site's certificate could not be verified. Somebody else may be answering in its place.\n"); break;
		default:
			// (the engine has no level while one page takes the place of another, nor when the site did not answer)
			if (aUrl.Left(6).CompareF(_L("https:")) == 0)
				out->AddL("Nothing is known about the connection: the page is still loading or could not be opened.\n");
			else if (aUrl.Left(5).CompareF(_L("http:")) == 0)
				out->AddL("The connection is not encrypted. What is sent and received can be read and changed on the way.\n");
			else
				out->AddL("This page did not come over a connection.\n");
			break;
			}
		con.protocol[sizeof con.protocol - 1] = con.cipher[sizeof con.cipher - 1] = 0;
		if (con.protocol[0])
			{
			out->AddL("\nProtocol: ");
			out->AddL(con.protocol);
			out->AddL("\nCipher: ");
			out->AddL(con.cipher);
			out->AddL("\n");
			}
		for (TInt i = 0; i < con.cert_count; ++i)
			{
			TInt error = PHE_CERT_OK;
			TInt len = aApi->get_certificate(aView, i, NULL, 0, &error);
			if (len <= 0)
				continue;
			out->AddL(i == 0 ? "\nCertificate of the site\n" : i == con.cert_count - 1 ? "\nAuthority\n" : "\nCertificate in between\n");
			if (const char* problem = ErrorText(error))
				{
				out->AddL("Problem: ");
				out->AddL(problem);
				out->AddL("\n");
				}
			HBufC8* der = HBufC8::NewLC(len);
			TPtr8 ptr(der->Des());
			ptr.SetLength(len);
			// (the engine's thread may have moved on to another page between the two calls)
			if (aApi->get_certificate(aView, i, const_cast<TUint8*>(ptr.Ptr()), len, &error) == len)
				{
				TRAPD(err, CertificateL(*out, *der, i));
				if (err == KErrNoMemory)
					User::Leave(err);
				if (err != KErrNone)
					out->AddL("(this device cannot read the certificate)\n");
				}
			CleanupStack::PopAndDestroy(der);
			}
		return out;
		}
	}

#endif
