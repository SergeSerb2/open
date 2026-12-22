// Ed25519 keys for updates, without Sparkle's code and without the Keychain.
// new FILE: write a private seed (mode 600) and print the public key.
// verify PUBLIC_KEY SIGNATURE FILE: exit 0 only for a valid signature.
import CryptoKit
import Foundation

let args = CommandLine.arguments
if args.count == 3, args[1] == "new" {
  let key = Curve25519.Signing.PrivateKey()
  let seed = key.rawRepresentation.base64EncodedData()
  guard FileManager.default.createFile(atPath: args[2], contents: seed,
                                       attributes: [.posixPermissions: 0o600]) else { exit(2) }
  print(key.publicKey.rawRepresentation.base64EncodedString())
} else if args.count == 5, args[1] == "verify",
          let raw = Data(base64Encoded: args[2]), let signature = Data(base64Encoded: args[3]),
          let key = try? Curve25519.Signing.PublicKey(rawRepresentation: raw),
          let data = try? Data(contentsOf: URL(fileURLWithPath: args[4]), options: .mappedIfSafe) {
  exit(key.isValidSignature(signature, for: data) ? 0 : 1)
} else {
  exit(2)
}
