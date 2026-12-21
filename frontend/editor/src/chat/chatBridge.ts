// Bridge to QWebChannel object `matrixChat` registered by gui/chat_bridge.{h,cc}. The desktop
// app owns the Authentik/CppWiki session and hands the broker-issued Matrix session to
// matrix-js-sdk; the browser never talks to the CppWiki backend directly.

export type ChatSession = {
  homeserver: string;
  userId: string;
  deviceId: string;
  accessToken: string;
  expiresAt: string;
  sessionId: string;
};

export type HuddleInfo = {
  invitationUrl: string;
  meetingRef: string;
  scheduledStart: string;
  scheduledEnd: string;
};

export type ChatBridgeClient = {
  requestSession(): void;
  onSessionReady(callback: (session: ChatSession) => void): () => void;
  onSessionFailed(callback: (message: string) => void): () => void;
  onSessionCleared(callback: () => void): () => void;
  requestHuddle(): void;
  openHuddle(invitationUrl: string): void;
  onHuddleReady(callback: (huddle: HuddleInfo) => void): () => void;
  onHuddleFailed(callback: (message: string) => void): () => void;
};

type QtSignal<Args extends unknown[]> = {
  connect(callback: (...args: Args) => void): void;
  disconnect(callback: (...args: Args) => void): void;
};

type QtChatBridge = {
  requestSession(): void;
  requestHuddle(): void;
  openHuddle(invitationUrl: string): void;
  sessionReady: QtSignal<[string, string, string, string, string, string]>;
  sessionFailed: QtSignal<[string]>;
  sessionCleared: QtSignal<[]>;
  huddleReady: QtSignal<[string, string, string, string]>;
  huddleFailed: QtSignal<[string]>;
};

type QtWindow = Window & {
  qt?: { webChannelTransport?: unknown };
  QWebChannel?: new (
    transport: unknown,
    callback: (channel: { objects: Record<string, unknown> }) => void,
  ) => void;
};

export function connectChatBridge(): Promise<ChatBridgeClient> {
  return new Promise((resolve, reject) => {
    const qtWindow = window as QtWindow;
    const transport = qtWindow.qt?.webChannelTransport;
    const QWebChannel = qtWindow.QWebChannel;
    if (!transport || !QWebChannel) {
      reject(new Error("QWebChannel is not available in this chat page."));
      return;
    }

    new QWebChannel(transport, (channel) => {
      const bridge = channel.objects.matrixChat as QtChatBridge | undefined;
      if (!bridge) {
        reject(new Error("The Matrix chat bridge was not registered."));
        return;
      }

      resolve({
        requestSession: () => bridge.requestSession(),
        onSessionReady: (callback) => {
          const listener = (
            homeserver: string,
            userId: string,
            deviceId: string,
            accessToken: string,
            expiresAt: string,
            sessionId: string,
          ) => {
            callback({ homeserver, userId, deviceId, accessToken, expiresAt, sessionId });
          };
          bridge.sessionReady.connect(listener);
          return () => bridge.sessionReady.disconnect(listener);
        },
        onSessionFailed: (callback) => {
          bridge.sessionFailed.connect(callback);
          return () => bridge.sessionFailed.disconnect(callback);
        },
        onSessionCleared: (callback) => {
          bridge.sessionCleared.connect(callback);
          return () => bridge.sessionCleared.disconnect(callback);
        },
        requestHuddle: () => bridge.requestHuddle(),
        openHuddle: (invitationUrl) => bridge.openHuddle(invitationUrl),
        onHuddleReady: (callback) => {
          const listener = (
            invitationUrl: string,
            meetingRef: string,
            scheduledStart: string,
            scheduledEnd: string,
          ) => {
            callback({ invitationUrl, meetingRef, scheduledStart, scheduledEnd });
          };
          bridge.huddleReady.connect(listener);
          return () => bridge.huddleReady.disconnect(listener);
        },
        onHuddleFailed: (callback) => {
          bridge.huddleFailed.connect(callback);
          return () => bridge.huddleFailed.disconnect(callback);
        },
      });
    });
  });
}
