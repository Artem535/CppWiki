// Small QWebChannel helper shared by the plugin web pages. The host injects qwebchannel.js and
// attaches the transport to window.qt before the page bundle runs.
export function getWebChannelObject<T>(objectName: string): Promise<T | null> {
  return new Promise((resolve) => {
    if (!window.qt?.webChannelTransport || !window.QWebChannel) {
      resolve(null);
      return;
    }
    new window.QWebChannel(window.qt.webChannelTransport, (channel) => {
      resolve((channel.objects[objectName] as T | undefined) ?? null);
    });
  });
}

export function parseJson<T>(json: string): T {
  return JSON.parse(json) as T;
}
