# Synthetic credential-storage PDF fixture

The three pages contain only the synthetic labels `page N top` and `page N bottom`.
The user password is `pw` and the owner password is `owner`. This intentionally
uses the legacy RC4-40 **PDF file format**, not the reader's credential-storage
encryption (which is provided by the operating system). The short legacy key
lets the regression test independently derive the file-history credential
using the PDF specification's revision-2 password algorithm.

The fixture was generated using PyMuPDF 1.26.6:

```python
import fitz

doc = fitz.open()
for n in range(1, 4):
    page = doc.new_page(width=612, height=792)
    page.insert_text((72, 72), f"page {n} top", fontsize=24)
    page.insert_text((72, 720), f"page {n} bottom", fontsize=24)
doc.save("credential-storage-rc4.pdf", encryption=fitz.PDF_ENCRYPT_RC4_40,
         user_pw="pw", owner_pw="owner")
doc.close()
```

The test does not require PyMuPDF or external PDF tools to run. The fixture
was independently checked for a rejected wrong password, correct password,
three readable pages, and the same five-byte file key derived by pypdf.
