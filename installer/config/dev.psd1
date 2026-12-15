# Local testing only (default build mode). Self-signed certificate - never used for the Store.
@{
    Subject      = 'CN=Amash Shafi Jami'     # becomes the manifest Publisher in dev builds
    PfxPassword  = 'bytevite-dev'
    IdentityName = 'AmashShafiJami.Bytevite' # deliberately different from the Store identity
}
