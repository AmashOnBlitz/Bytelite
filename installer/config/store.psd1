# Microsoft Store identity. Only used by:  build-installer.ps1 -Store   (or build-msix.ps1 -Store)
#
# Copy these EXACTLY from Partner Center:
#   Product management > Product identity
# Do not guess or edit them - a mismatch makes the upload fail validation.
@{
    IdentityName         = '31645Bytevite.Bytelite'
    Publisher            = 'CN=05C3591D-62C8-4920-BC47-F8CB0DE37152'
    PublisherDisplayName = 'Bytevite'
    DisplayName          = 'Bytelite'
    HeadlessAppBypass    = $false
}
