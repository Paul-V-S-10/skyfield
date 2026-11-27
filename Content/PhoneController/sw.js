// Skyfield RC controller - service worker (only used where the browser allows one: localhost / https).
// Network only: the page always comes fresh from the simulator.
self.addEventListener('install', () => self.skipWaiting());
self.addEventListener('activate', (e) => e.waitUntil(self.clients.claim()));
self.addEventListener('fetch', () => {});
