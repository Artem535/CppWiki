import { useEffect, useRef, useState } from "react";
import type { MatrixClient } from "matrix-js-sdk";
import {
  errorMessage,
  formatBytes,
  formatDuration,
  type AttachmentView,
  type ReactionView,
} from "./chatModel";
import { loadMatrixMediaObjectUrl } from "./matrixMedia";

function FileIcon() {
  return (
    <svg width="17" height="17" viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2" strokeLinecap="round" strokeLinejoin="round">
      <path d="M15 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V7Z" />
      <path d="M14 2v4a2 2 0 0 0 2 2h4" />
    </svg>
  );
}

const WAVEFORM = [6, 13, 19, 10, 16, 8, 21, 12, 18, 7, 15, 11, 20, 9, 14, 6, 17, 10, 22, 8, 13, 7];

function VoiceClip({ media }: { media: AttachmentView }) {
  const audioRef = useRef<HTMLAudioElement | null>(null);
  const [playing, setPlaying] = useState(false);
  const [durationMs, setDurationMs] = useState(media.durationMs);

  useEffect(() => {
    setDurationMs(media.durationMs);
    setPlaying(false);
  }, [media.durationMs, media.sourceUrl]);

  const toggle = () => {
    const audio = audioRef.current;
    if (!audio) {
      return;
    }
    if (audio.paused) {
      void audio
        .play()
        .then(() => setPlaying(true))
        .catch(() => setPlaying(false));
    } else {
      audio.pause();
      setPlaying(false);
    }
  };

  return (
    <>
      <div className="voice-clip">
        <button
          className="play-btn"
          type="button"
          title={playing ? "Pause voice clip" : "Play voice clip"}
          aria-label={playing ? "Pause voice clip" : "Play voice clip"}
          disabled={!media.sourceUrl}
          onClick={toggle}
        >
          {playing ? "❚❚" : "▶"}
        </button>
        <span className="waveform" aria-hidden="true">
          {WAVEFORM.map((height, index) => (
            <span key={index} style={{ height }} />
          ))}
        </span>
        <span className="voice-duration">{formatDuration(durationMs)}</span>
      </div>
      <div className="voice-caption">
        Voice clip
      </div>
      {media.sourceUrl ? (
        <audio
          ref={audioRef}
          src={media.sourceUrl}
          preload="metadata"
          hidden
          onLoadedMetadata={(event) => {
            const seconds = event.currentTarget.duration;
            if (Number.isFinite(seconds) && seconds > 0) {
              setDurationMs(seconds * 1000);
            }
          }}
          onEnded={() => setPlaying(false)}
        />
      ) : null}
    </>
  );
}

function FileCard({ media }: { media: AttachmentView }) {
  const meta = [formatBytes(media.size), media.mimetype, media.encrypted ? "Encrypted" : ""]
    .filter(Boolean)
    .join(" · ");
  const body = (
    <>
      <span className="file-icon">
        <FileIcon />
      </span>
      <span className="file-info">
        <span className="file-name">{media.filename}</span>
        <span className="file-meta">{meta}</span>
      </span>
    </>
  );

  if (media.sourceUrl) {
    return (
      <a className="file-card" href={media.sourceUrl} target="_blank" rel="noreferrer">
        {body}
      </a>
    );
  }
  return <div className="file-card">{body}</div>;
}

function useResolvedMediaUrl(
  client: MatrixClient | null,
  media: AttachmentView,
): { url: string | null; loading: boolean; error: string } {
  const [url, setUrl] = useState<string | null>(null);
  const [loading, setLoading] = useState(true);
  const [error, setError] = useState("");

  useEffect(() => {
    setUrl(null);
    setLoading(true);
    setError("");
    if (!client) {
      setLoading(false);
      setError("The Matrix session is not ready.");
      return;
    }

    let cancelled = false;
    let objectUrl: string | null = null;
    void loadMatrixMediaObjectUrl(client, media)
      .then((resolvedUrl) => {
        if (cancelled) {
          URL.revokeObjectURL(resolvedUrl);
          return;
        }
        objectUrl = resolvedUrl;
        setUrl(resolvedUrl);
        setLoading(false);
      })
      .catch((loadError: unknown) => {
        if (!cancelled) {
          setError(errorMessage(loadError));
          setLoading(false);
        }
      });

    return () => {
      cancelled = true;
      if (objectUrl) {
        URL.revokeObjectURL(objectUrl);
      }
    };
  }, [client, media.sourceUrl, media.encrypted, media.encryptedFile, media.mimetype]);

  return { url, loading, error };
}

export function MessageMedia({
  media,
  client,
}: {
  media: AttachmentView;
  client: MatrixClient | null;
}) {
  const resolved = useResolvedMediaUrl(client, media);
  if (resolved.loading) {
    return <div className="media-status">Loading attachment…</div>;
  }
  if (resolved.error || !resolved.url) {
    return <div className="media-status error">Could not load attachment: {resolved.error || "no media URL"}</div>;
  }

  const resolvedMedia: AttachmentView = { ...media, sourceUrl: resolved.url };
  if (media.kind === "audio") {
    return <VoiceClip media={resolvedMedia} />;
  }
  if (media.kind === "image") {
    return (
      <a className="image-link" href={resolved.url} target="_blank" rel="noreferrer">
        <img className="image-preview" src={resolved.url} alt={media.filename} loading="lazy" />
      </a>
    );
  }
  return <FileCard media={resolvedMedia} />;
}

export function Reactions({
  reactions,
  onToggle,
}: {
  reactions: ReactionView[];
  onToggle: (key: string) => void;
}) {
  if (reactions.length === 0) {
    return null;
  }
  return (
    <div className="reactions">
      {reactions.map((reaction) => (
        <button
          key={reaction.key}
          className={`reaction${reaction.active ? " active" : ""}`}
          type="button"
          title={reaction.active ? "Remove your reaction" : "React"}
          onClick={() => onToggle(reaction.key)}
        >
          {reaction.key} {reaction.count}
        </button>
      ))}
    </div>
  );
}
