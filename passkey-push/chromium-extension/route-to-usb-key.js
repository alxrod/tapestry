// passkey-push: route website passkey requests to the USB security key.
//
// Sites list each of your passkeys with how it can be reached. A passkey created
// on an iPhone says "internal" / "hybrid" but not "usb", so Chromium skips USB
// keys and shows only its own phone QR code, which cable-uhid-bridge never sees.
// This runs in the page before the site's own code and, for every passkey request:
//   - drops the per-passkey "transports" list, so Chromium considers every route
//   - adds hints: ["security-key"], so Chromium opens the USB-key route first
// Nothing else in the request changes, and the response isn't touched.
// Passkey autofill (mediation: "conditional") is left alone; it's Chromium's own flow.
(() => {
  const credentials = navigator.credentials;
  if (!credentials || typeof credentials.get !== "function") return;

  const withoutTransports = (list) =>
    Array.isArray(list) ? list.map(({ transports, ...credential }) => credential) : list;

  const route = (options) => {
    const publicKey = options && options.publicKey;
    if (!publicKey || options.mediation === "conditional") return options;
    return {
      ...options,
      publicKey: {
        ...publicKey,
        hints: ["security-key"],
        ...(publicKey.allowCredentials && { allowCredentials: withoutTransports(publicKey.allowCredentials) }),
      },
    };
  };

  const get = credentials.get.bind(credentials);
  const create = credentials.create.bind(credentials);
  credentials.get = function get_(options) { return get(route(options)); };
  credentials.create = function create_(options) { return create(route(options)); };
})();
