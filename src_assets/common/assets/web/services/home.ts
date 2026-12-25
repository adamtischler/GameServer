// Client for the Home API. The Home window signs in with a one-time code from
// its own address; a browser that is already signed in to the web UI can open
// the same page with its normal login.
import { ApiError, apiRequest } from '@/api/client';

const TOKEN_KEY = 'gameserver.home.token';

export interface HomeSession {
  active: boolean;
  yours: boolean;
  home: boolean;
  app: { uuid: string; name: string; is_home: boolean } | null;
}

export interface HomeApp {
  uuid: string;
  name: string;
  source: string;
  collections: string[];
  cover_version?: string | number;
  needs_reconnect: boolean;
}

export interface HomeLibrary {
  session: HomeSession;
  apps: HomeApp[];
  collections: { name: string; apps: string[] }[];
  actions: { id: string; label: string }[];
  install_providers: string[];
}

export interface InstallableGame {
  provider: string;
  id: string;
  name: string;
  collections: string[];
  image_url?: string;
}

export interface InstallProgress {
  provider: string;
  id: string;
  name: string;
  state: string;
  percent: number | null;
}

function storedToken(): string {
  try {
    return window.sessionStorage.getItem(TOKEN_KEY) ?? '';
  } catch {
    return '';
  }
}

let token = storedToken();

/** Exchange the one-time code in the address for a token, then hide the code. */
export async function signInToHome(): Promise<void> {
  const code = new URLSearchParams(window.location.hash.slice(1)).get('code');
  if (!code) return;
  window.history.replaceState(window.history.state, '', window.location.pathname);
  const response = await fetch('/api/home/v1/token', {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify({ code }),
  });
  if (!response.ok) throw new ApiError('request-failed', response.status);
  token = String(((await response.json()) as { token?: unknown }).token ?? '');
  try {
    window.sessionStorage.setItem(TOKEN_KEY, token);
  } catch {
    // The token then lasts until this window is reloaded.
  }
}

async function homeFetch(path: string, init: RequestInit = {}): Promise<Response> {
  const headers = new Headers(init.headers);
  if (token) headers.set('X-GameServer-Home', token);
  const response = await fetch(`/api/home/v1/${path}`, { ...init, headers });
  if (!response.ok) {
    const payload: unknown = await response.json().catch(() => null);
    throw new ApiError('request-failed', response.status, payload);
  }
  return response;
}

export async function homeGet<T>(path: string): Promise<T> {
  return (await (await homeFetch(path)).json()) as T;
}

export async function homePost<T>(path: string, body: Record<string, unknown>): Promise<T> {
  // Without a Home token this is a normal web UI request and needs its CSRF token.
  if (!token) return apiRequest<T>(`/api/home/v1/${path}`, { method: 'POST', json: body as never });
  const response = await homeFetch(path, {
    method: 'POST',
    headers: { 'Content-Type': 'application/json' },
    body: JSON.stringify(body),
  });
  return (await response.json()) as T;
}

/** Covers need the token header, so they cannot be plain image addresses. */
export async function homeCover(uuid: string): Promise<string> {
  const response = await homeFetch(`cover/${encodeURIComponent(uuid)}`);
  return URL.createObjectURL(await response.blob());
}

export function homeErrorMessage(cause: unknown): string {
  if (!(cause instanceof ApiError)) return '';
  const message = (cause.payload as { error?: unknown } | null | undefined)?.error;
  return typeof message === 'string' ? message : '';
}
